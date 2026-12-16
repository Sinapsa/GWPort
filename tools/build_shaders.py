"""Compile the screen filter shaders to DXIL headers.

EngineRewrite/bflibrary/src/x86-win-sdl/shaders/*.frag.hlsl ->
<name>.frag.dxil.h (a byte array for SDL_CreateGPUShader, Direct3D 12).
Needs the Windows SDK's dxc.exe (dxil.dll beside it signs the DXIL). The
headers are committed, so the normal build does not need the SDK.

    py -3.11 tools/build_shaders.py
"""
import glob
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SHADERS = os.path.join(HERE, "..", "EngineRewrite", "bflibrary", "src", "x86-win-sdl", "shaders")


def find_dxc():
    found = sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\10.*\x64\dxc.exe"))
    if not found:
        sys.exit("dxc.exe not found (Windows SDK)")
    return found[-1]


def main():
    dxc = find_dxc()
    for src in sorted(glob.glob(os.path.join(SHADERS, "*.frag.hlsl"))):
        name = os.path.basename(src)[:-len(".hlsl")]           # crt.frag
        ident = name.replace(".", "_") + "_dxil"               # crt_frag_dxil
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "out.dxil")
            r = subprocess.run([dxc, "-nologo", "-T", "ps_6_0", "-E", "main", "-O3", src, "-Fo", out],
                               capture_output=True, text=True)
            if r.returncode:
                sys.exit(f"{name}: {r.stderr or r.stdout}")
            data = open(out, "rb").read()
        lines = [f"/* {name}.hlsl compiled by tools/build_shaders.py (dxc ps_6_0); do not edit */",
                 f"static const unsigned char {ident}[] = {{"]
        for i in range(0, len(data), 16):
            lines.append("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",")
        lines.append("};")
        with open(os.path.join(SHADERS, name + ".dxil.h"), "w", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        print(f"{name}: {len(data)} bytes")


if __name__ == "__main__":
    main()
