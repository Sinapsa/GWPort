"""Convert RetroArch slang shader presets into DXIL pass chains for the port.

    py -3.11 tools/build_slang.py

Reads the presets listed in CHAINS (EngineRewrite/bflibrary/src/x86-win-sdl/
shaders/slang/, copied from libretro/slang-shaders) and writes, per chain,
shaders/chain_<name>.h: one DXIL fragment shader per pass plus a table of the
passes (scale rules, filtering, float targets, aliases, the textures each pass
samples). The runner is in sscreen.cpp (struct ChainPass).

How a slang pass becomes a pass for SDL's GPU renderer:
- SDL draws a textured quad with its own vertex shader (outputs: colour at
  TEXCOORD0, texture position at TEXCOORD1). The slang vertex shader's body
  therefore runs at the start of the fragment shader (vs_main), with its
  outputs as plain globals and TexCoord = the interpolated position. Only
  values linear in the position survive that unchanged, which holds for the
  passes used here.
- Parameters (#pragma parameter, the push constant / UBO members that are not
  sizes or the frame count) become constants: the preset's value, else the
  default.
- SourceSize, OriginalSize, OutputSize, FinalViewportSize, FrameCount,
  FrameDirection and every <Texture>Size come from one uniform block at
  set 3 / binding 0 (C side: struct ChainUniforms).
- The samplers are renumbered set 2, binding 0..n in the order they are
  declared; binding 0 is the texture SDL draws, the rest are bound through
  the render state (SDL_GPURenderStateCreateInfo.sampler_bindings).
- glslang -> SPIR-V, SPIRV-Cross -> HLSL (shader model 6.0: the sets become
  register spaces), dxc -> DXIL (signed by the Windows SDK's dxil.dll).

Tools: glslangValidator and spirv-cross (msys2 mingw-w64-x86_64-glslang,
-spirv-cross), dxc (Windows SDK).
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SHADERS = os.path.normpath(os.path.join(HERE, "..", "EngineRewrite", "bflibrary", "src", "x86-win-sdl", "shaders"))
SLANG = os.path.join(SHADERS, "slang")
GLSLANG = r"C:\msys64\mingw64\bin\glslangValidator.exe"
SPVCROSS = r"C:\msys64\mingw64\bin\spirv-cross.exe"

# name -> preset (relative to shaders/slang)
CHAINS = {
    "guest": "crt/crt-guest-advanced.slangp",
    "guest_ntsc": "crt/crt-guest-advanced-ntsc.slangp",
    "ntsc": "gw/gw-ntsc.slangp",
}

# the port's own parameter values, over the presets' (v0.9.59). interm 0:
# no interlacing. crt-guest takes a picture of 375 lines or more (inter) as
# interlaced and shows its odd and even lines in turn, frame by frame: the
# game's 480 and 540 lines strobed (user: menus, films, briefing, Classic).
PORT_PARAMS = {"interm": 0.0}

BUILTIN = {"SourceSize", "OriginalSize", "OutputSize", "FinalViewportSize", "FrameCount", "FrameDirection"}
MAX_TEX = 10

# per-file text patches applied to the fragment code before compiling
# (global initialisers that read the vertex outputs must run after vs_main)
PATCHES = {
    "ntsc-pass1.slang": [
        (r"mat3 mix_mat = mat3\(([^;]*)\);", r"#define mix_mat mat3(\1)"),
    ],
}


def find_dxc():
    found = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\10.*\x64\dxc.exe"))
    if not found:
        sys.exit("dxc.exe not found (Windows SDK)")
    return found[-1]


def read_preset(path):
    kv = {}
    for line in open(path, encoding="utf-8"):
        line = line.split("#", 1)[0].strip()
        m = re.match(r'([\w.-]+)\s*=\s*"?([^"]*)"?$', line)
        if m:
            kv[m.group(1)] = m.group(2).strip()
    n = int(kv["shaders"])
    passes = []
    base = os.path.dirname(path)
    for i in range(n):
        g = lambda k, d=None: kv.get(f"{k}{i}", d)
        st = g("scale_type", "source")
        sc = float(g("scale", "1.0"))
        p = {
            "file": os.path.normpath(os.path.join(base, g("shader"))),
            "alias": g("alias", "") or "",
            "linear": g("filter_linear", "false") == "true",
            "float": g("float_framebuffer", "false") == "true",
            "stx": g("scale_type_x", st), "sty": g("scale_type_y", st),
            "sx": float(g("scale_x", sc)), "sy": float(g("scale_y", sc)),
        }
        passes.append(p)
    known = re.compile(r"(shader|filter_linear|scale|scale_type|scale_x|scale_y|scale_type_x|scale_type_y|alias|"
                       r"float_framebuffer|srgb_framebuffer|mipmap_input|wrap_mode|frame_count_mod)\d+$")
    params = {k: float(v) for k, v in kv.items()
              if not known.match(k) and k not in ("shaders", "textures") and not k.startswith("SamplerLUT")
              and re.match(r"^-?[\d.]+$", v)}
    return passes, params


def members(block):
    out = []
    for decl in block.split(";"):
        decl = decl.strip()
        if not decl:
            continue
        m = re.match(r"(?:\w+\s+)?(float|vec[234]|mat[234]|uint|int)\s+(.*)$", decl, re.S)
        if not m:
            continue
        for name in m.group(2).split(","):
            out.append(name.strip())
    return out


def convert(path, overrides, log):
    src = open(path, encoding="utf-8").read()
    defaults = {}
    for m in re.finditer(r'#pragma parameter\s+(\S+)\s+"[^"]*"\s+(-?[\d.]+)', src):
        defaults[m.group(1)] = float(m.group(2))
    src = re.sub(r"^\s*#pragma (parameter|name|format).*$", "", src, flags=re.M)
    insts = []
    blk_members = []
    def take_block(m):
        insts.append(m.group(2))
        blk_members.extend(members(m.group(1)))
        return ""
    src = re.sub(r"layout\s*\(\s*push_constant\s*\)\s*uniform\s+\w+\s*\{(.*?)\}\s*(\w+)\s*;", take_block, src, flags=re.S)
    src = re.sub(r"layout\s*\(\s*std140[^)]*\)\s*uniform\s+\w+\s*\{(.*?)\}\s*(\w+)\s*;", take_block, src, flags=re.S)
    m = re.search(r"#pragma stage vertex(.*?)#pragma stage fragment(.*)$", src, re.S)
    if not m:
        sys.exit(f"{path}: no stages")
    common, vert, frag = src[:m.start()], m.group(1), m.group(2)
    common = common.replace("#version 450", "")

    for a, b in PATCHES.get(os.path.basename(path), []):
        frag, n = re.subn(a, b, frag, flags=re.S)
        if not n:
            sys.exit(f"{path}: patch {a!r} found nothing")

    # samplers in declaration order (fragment)
    samplers = []
    def samp(m):
        samplers.append(m.group(1))
        return f"layout(set = 2, binding = {len(samplers) - 1}) uniform sampler2D {m.group(1)};"
    frag = re.sub(r"layout\s*\([^)]*binding\s*=\s*\d+[^)]*\)\s*uniform\s+sampler2D\s+(\w+)\s*;", samp, frag)
    sizes = list(samplers)

    def ref(m):
        name = m.group(2)
        if name == "MVP":
            return "mat4(1.0)"
        if name in BUILTIN:
            return f"G.{name}"
        if name.endswith("Size"):
            tex = name[:-4]
            if tex not in sizes:
                sizes.append(tex)
            return f"G.TexSize[{sizes.index(tex)}]"
        if name not in used_params:
            used_params.append(name)
        return f"P_{name}"
    used_params = []
    pat = re.compile(r"\b(" + "|".join(insts) + r")\.(\w+)") if insts else None
    if pat:
        common, vert, frag = (pat.sub(ref, t) for t in (common, vert, frag))
    if len(sizes) > MAX_TEX:
        sys.exit(f"{path}: {len(sizes)} textures, at most {MAX_TEX}")

    # vertex: outputs become globals, its main runs first in the fragment
    vouts = re.findall(r"layout\s*\(\s*location\s*=\s*\d+\s*\)\s*out\s+(\w+)\s+(\w+)\s*;", vert)
    vert = re.sub(r"layout\s*\(\s*location\s*=\s*\d+\s*\)\s*(in|out)\s+\w+\s+\w+\s*;", "", vert)
    vert = re.sub(r"^.*gl_Position.*$", "", vert, flags=re.M)
    vert = re.sub(r"\bvoid\s+main\s*\(\s*(void)?\s*\)", "void vs_main()", vert)
    vert = re.sub(r"\bTexCoord\b", "sdl_uv", vert)
    fouts = re.findall(r"layout\s*\(\s*location\s*=\s*0\s*\)\s*out\s+vec4\s+(\w+)\s*;", frag)
    if not fouts:
        sys.exit(f"{path}: no fragment output")
    frag = re.sub(r"layout\s*\(\s*location\s*=\s*\d+\s*\)\s*in\s+\w+\s+\w+\s*;", "", frag)
    frag = re.sub(r"\bvoid\s+main\s*\(\s*(void)?\s*\)", "void slang_main()", frag)

    defs = []
    for p in used_params:
        v = overrides.get(p, defaults.get(p))
        if v is None:
            log.append(f"  {os.path.basename(path)}: parameter {p} has no default, 0")
            v = 0.0
        defs.append(f"#define P_{p} {v!r}")
    out = ["#version 450",
           "layout(std140, set = 3, binding = 0) uniform ChainUniforms {",
           "    vec4 SourceSize; vec4 OriginalSize; vec4 OutputSize; vec4 FinalViewportSize;",
           "    uint FrameCount; int FrameDirection; uint pad0; uint pad1;",
           f"    vec4 TexSize[{MAX_TEX}];",
           "} G;",
           "layout(location = 0) in vec4 sdl_color;",
           "layout(location = 1) in vec2 sdl_uv;"]
    out += defs
    out += [f"{t} {n};" for t, n in vouts]
    out += [common, vert, frag,
            "void main()", "{", "    vs_main();", "    slang_main();",
            f"    {fouts[0]} *= sdl_color;", "}"]
    return "\n".join(out), samplers, sizes


def compile_pass(text, name, dxc, tmp):
    f = os.path.join(tmp, name + ".frag")
    open(f, "w", encoding="utf-8").write(text)
    spv, hlsl, dxil = f + ".spv", f + ".hlsl", f + ".dxil"
    for cmd in ([GLSLANG, "-V", "--target-env", "vulkan1.0", "-S", "frag", f, "-o", spv],
                [SPVCROSS, spv, "--hlsl", "--shader-model", "60", "--output", hlsl],
                [dxc, "-nologo", "-T", "ps_6_0", "-E", "main", "-O3", hlsl, "-Fo", dxil]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            keep = os.path.join(SHADERS, "failed_" + name + ".frag")
            open(keep, "w", encoding="utf-8").write(text)
            sys.exit(f"{name}: {os.path.basename(cmd[0])} failed (source kept in {keep}):\n{r.stdout}\n{r.stderr}")
    return open(dxil, "rb").read()


def c_bytes(ident, data):
    lines = [f"static const unsigned char {ident}[] = {{"]
    for i in range(0, len(data), 20):
        lines.append("    " + ",".join(f"0x{b:02x}" for b in data[i:i + 20]) + ",")
    lines.append("};")
    return lines


def scale_code(t):
    return {"source": "CHAIN_SOURCE", "viewport": "CHAIN_VIEWPORT", "absolute": "CHAIN_ABSOLUTE"}[t]


def main():
    dxc = find_dxc()
    for chain, preset in CHAINS.items():
        passes, overrides = read_preset(os.path.join(SLANG, preset))
        overrides.update(PORT_PARAMS)
        log = []
        out = [f"/* {preset} converted by tools/build_slang.py; do not edit.",
               " * The shaders are GPL-2.0-or-later (guest(r) and others; see shaders/slang/README.md). */"]
        table = []
        with tempfile.TemporaryDirectory() as tmp:
            for i, p in enumerate(passes):
                text, samplers, sizes = convert(p["file"], overrides, log)
                data = compile_pass(text, f"{chain}_{i}", dxc, tmp)
                ident = f"chain_{chain}_{i}"
                out += c_bytes(ident, data)
                names = ", ".join(f'"{s}"' for s in sizes)
                table.append(f'    {{ {ident}, sizeof {ident}, "{p["alias"]}", {int(p["linear"])}, {int(p["float"])}, '
                             f'{scale_code(p["stx"])}, {scale_code(p["sty"])}, {p["sx"]}f, {p["sy"]}f, '
                             f'{len(samplers)}, {len(sizes)}, {{ {names} }} }},  /* {os.path.basename(p["file"])} */')
                print(f"{chain} {i}: {os.path.basename(p['file'])}: {len(data)} bytes, textures {sizes}")
        out.append(f"static const ChainPass chain_{chain}[] = {{")
        out += table
        out.append("};")
        with open(os.path.join(SHADERS, f"chain_{chain}.h"), "w", newline="\n") as f:
            f.write("\n".join(out) + "\n")
        for l in log:
            print(l)


if __name__ == "__main__":
    main()
