/* Thunks letting game code call C replacement functions.
 *
 * Watcom passes the first four arguments in EAX, EDX, EBX, ECX, returns in
 * EAX and expects every other register preserved. GCC's cdecl expects
 * arguments on the stack and may clobber ECX and EDX. Each thunk saves ECX and
 * EDX, pushes the register arguments for C and calls the replacement.
 *
 * WC_THUNK name, nargs  defines _wct_<name>, which calls C function <name>.
 * Only register arguments are supported (functions with at most 4 arguments). */
        .macro WC_THUNK name, nargs
        .globl  _wct_\name
_wct_\name:
        push    %ecx
        push    %edx
        .if \nargs >= 4
        push    %ecx
        .endif
        .if \nargs >= 3
        push    %ebx
        .endif
        .if \nargs >= 2
        push    %edx
        .endif
        .if \nargs >= 1
        push    %eax
        .endif
        cld
        call    _\name
        add     $(4 * \nargs), %esp
        pop     %edx
        pop     %ecx
        ret
        .endm

        .text
        /* CD audio (replaces the sound library's cd_ctrl module) */
        WC_THUNK cd_hook_init, 0
        WC_THUNK cd_hook_play, 3
        WC_THUNK cd_hook_stop, 1
        WC_THUNK cd_hook_resume, 1
        WC_THUNK cd_hook_set_volume, 1
        WC_THUNK cd_hook_get_volume, 0
        WC_THUNK cd_hook_mscdex_version, 0
        WC_THUNK snd_debug_print, 1
        WC_THUNK AILSDL_ms_clock, 0
        /* S.EXE's VESA queries (s_exe.c) */
        WC_THUNK s_vbe_present, 0
        WC_THUNK s_frame_limit, 1
        WC_THUNK s_vbe_mode_ok, 1
        WC_THUNK s_vbe_mode_info, 1

/* CDECL_THUNK name, nargs  defines _wcs_<name> for game functions that take
 * their arguments on the stack (Watcom __cdecl): copies the arguments and
 * preserves ECX/EDX as well, which the original functions did. */
        .macro CDECL_THUNK name, nargs
        .globl  _wcs_\name
_wcs_\name:
        push    %ecx
        push    %edx
        .rept \nargs
        pushl   (12 + 4 * (\nargs - 1))(%esp)
        .endr
        cld
        call    _\name
        add     $(4 * \nargs), %esp
        pop     %edx
        pop     %ecx
        ret
        .endm

        /* Miles AIL 3.03 replacement (EngineRewrite bfsoundlib/src/x86-win-sdl/ail_sdl.c), cdecl */
        CDECL_THUNK specinfo_tip, 5
        CDECL_THUNK AILSDL_startup, 0
        CDECL_THUNK AILSDL_shutdown, 0
        CDECL_THUNK AILSDL_set_preference, 2
        CDECL_THUNK AILSDL_read_INI, 2
        CDECL_THUNK AILSDL_register_timer, 1
        CDECL_THUNK AILSDL_set_timer_user, 2
        CDECL_THUNK AILSDL_set_timer_period, 2
        CDECL_THUNK AILSDL_set_timer_frequency, 2
        CDECL_THUNK AILSDL_set_timer_divisor, 2
        CDECL_THUNK AILSDL_interrupt_divisor, 0
        CDECL_THUNK AILSDL_start_timer, 1
        CDECL_THUNK AILSDL_start_all_timers, 0
        CDECL_THUNK AILSDL_stop_timer, 1
        CDECL_THUNK AILSDL_stop_all_timers, 0
        CDECL_THUNK AILSDL_release_timer_handle, 1
        CDECL_THUNK AILSDL_release_all_timers, 0
        CDECL_THUNK AILSDL_install_DIG_INI, 1
        CDECL_THUNK AILSDL_install_DIG_driver_file, 2
        CDECL_THUNK AILSDL_uninstall_DIG_driver, 1
        CDECL_THUNK AILSDL_allocate_sample_handle, 1
        CDECL_THUNK AILSDL_release_sample_handle, 1
        CDECL_THUNK AILSDL_init_sample, 1
        CDECL_THUNK AILSDL_set_sample_file, 3
        CDECL_THUNK AILSDL_set_sample_address, 3
        CDECL_THUNK AILSDL_set_sample_type, 3
        CDECL_THUNK AILSDL_start_sample, 1
        CDECL_THUNK s_start_sample, 1
        CDECL_THUNK AILSDL_stop_sample, 1
        CDECL_THUNK AILSDL_resume_sample, 1
        CDECL_THUNK AILSDL_end_sample, 1
        CDECL_THUNK AILSDL_set_sample_playback_rate, 2
        CDECL_THUNK AILSDL_set_sample_volume, 2
        CDECL_THUNK AILSDL_set_sample_pan, 2
        CDECL_THUNK AILSDL_set_sample_loop_count, 2
        CDECL_THUNK AILSDL_sample_status, 1
        CDECL_THUNK AILSDL_sample_playback_rate, 1
        CDECL_THUNK AILSDL_sample_volume, 1
        CDECL_THUNK AILSDL_sample_pan, 1
        CDECL_THUNK AILSDL_sample_loop_count, 1
        CDECL_THUNK AILSDL_set_digital_master_volume, 2
        CDECL_THUNK AILSDL_digital_master_volume, 1
        CDECL_THUNK AILSDL_minimum_sample_buffer_size, 3
        CDECL_THUNK AILSDL_sample_buffer_ready, 1
        CDECL_THUNK AILSDL_load_sample_buffer, 4
        CDECL_THUNK AILSDL_set_sample_position, 2
        CDECL_THUNK AILSDL_sample_position, 1
        CDECL_THUNK AILSDL_register_SOB_callback, 2
        CDECL_THUNK AILSDL_register_EOB_callback, 2
        CDECL_THUNK AILSDL_register_EOS_callback, 2
        CDECL_THUNK AILSDL_register_EOF_callback, 2
        CDECL_THUNK AILSDL_set_sample_user_data, 3
        CDECL_THUNK AILSDL_sample_user_data, 2
        CDECL_THUNK AILSDL_active_sample_count, 1
        CDECL_THUNK AILSDL_install_MDI_INI, 1
        CDECL_THUNK AILSDL_install_MDI_driver_file, 2
        CDECL_THUNK AILSDL_uninstall_MDI_driver, 1
        CDECL_THUNK AILSDL_allocate_sequence_handle, 1
        CDECL_THUNK AILSDL_sequence_noop, 1
        CDECL_THUNK AILSDL_init_sequence, 3
        CDECL_THUNK AILSDL_sequence_noop3, 3
        CDECL_THUNK AILSDL_sequence_noop2, 2
        CDECL_THUNK AILSDL_sequence_status, 1

        /* EngineRewrite bflibrary x86-win-sdl: screen and palette */
        WC_THUNK LbScreenFindVideoModes, 0
        WC_THUNK LbScreenSwap, 0
        WC_THUNK LbScreenWaitVbi, 0
        CDECL_THUNK vid_screen_setup, 4
        CDECL_THUNK LbPaletteSet, 1

        /* VGA window emulation (vga.c) */
        WC_THUNK vid_vesa_set_page, 1
        WC_THUNK vid_interface_switch, 0
        WC_THUNK vid_options_hit, 1
        WC_THUNK vid_level_hit, 2
        WC_THUNK map_strip_window, 4
        WC_THUNK map_strip_window_thing, 4
        WC_THUNK map_strip_clip, 4
        WC_THUNK map_centre_on, 4
        WC_THUNK specinfo_box_text, 4
        WC_THUNK specinfo_tip_show, 4
        WC_THUNK specinfo_tip_width, 4
        WC_THUNK zoom_cursor_draw, 4
        WC_THUNK zoom_mouse_place, 4
        WC_THUNK zoom_msg_text, 4
        WC_THUNK zoom_drag_draw, 4
        WC_THUNK zoom_menu_draw, 4
        WC_THUNK zoom_menu_clip, 4
        WC_THUNK zoom_help_draw, 1
        WC_THUNK goophelp_set, 4
        WC_THUNK modern_turn, 4
        WC_THUNK zoom_tip, 4
        /* LbDrawBoxCoords call (0xe097): x1, y1, x2, y2 in registers and
         * the colour on the stack, which the callee pops (ret 4) */
        .globl  _wct_zoom_box_draw
_wct_zoom_box_draw:
        push    %ecx
        push    %edx
        push    %ecx
        push    %ebx
        push    %edx
        push    %eax
        cld
        call    _zoom_box_draw
        add     $16, %esp
        pop     %edx
        pop     %ecx
        ret     $4
        WC_THUNK map_sprite_draw0, 4
        WC_THUNK map_project, 4
        WC_THUNK map_project_base, 4
        WC_THUNK gamefix_pls_order, 4
        WC_THUNK gamefix_list_setup, 4
        WC_THUNK gamefix_list_busy, 4
        WC_THUNK gamefix_topo_update, 4
        WC_THUNK net_exchange_turn, 4
        WC_THUNK net_text_width, 4
        WC_THUNK net_mp_draw, 4
        WC_THUNK map_sprite_draw1, 4
        WC_THUNK map_sprite_draw2, 4

/* Map sprites in the strip under the side panel (mapsprites.c). Called in
 * place of short instruction sequences; each ends like the code it replaces.
 * The draw stubs jump to the thing's Draw (vtable +0x24), which returns to
 * the NOPs after the patched call. */
        .globl  _map_stub_cull
_map_stub_cull:                         /* was: cmp $-40, ebx; jl cull */
        cmpl    _map_cull_left, %ebx
        jl      1f
        ret
1:      push    %eax
        mov     _map_cull_target, %eax
        mov     %eax, 4(%esp)
        pop     %eax
        ret

        .globl  _map_stub_draw_ebp
_map_stub_draw_ebp:                     /* DrawMapSprites */
        movswl  2(%ecx), %edx
        add     _map_strip_dx, %edx
        jmp     *0x24(%ebp)

        .globl  _map_stub_draw_edi
_map_stub_draw_edi:                     /* StaticSetZones, static things */
        movswl  2(%esi), %edx
        add     _map_strip_dx, %edx
        movswl  %ax, %ebx
        mov     %ecx, %eax
        jmp     *0x24(%edi)

/* Inlined MapDisplay::IsOnScreen (mapsprites.c): x is view relative, so the
 * strip under the panel has x < 0. The `test eax, eax` before is made to
 * always pass; these replace `mov $W, reg` (x = eax) and `cmp $H, eax`
 * (y = eax). A negative x passes when x >= map_os_xmin (-leftEdge while the
 * strip is on, else 0) and then needs y >= 480. */
        .globl  _map_os_x_ebx
_map_os_x_ebx:
        mov     _map_os_w, %ebx
        movb    $0, _map_os_xneg
        test    %eax, %eax
        jge     1f
        cmp     _map_os_xmin, %eax
        jl      2f
        movb    $1, _map_os_xneg
1:      ret
2:      mov     $0xc0000000, %ebx        /* x - reg >= 0: the jge fails it */
        ret

        .globl  _map_os_x_edx
_map_os_x_edx:
        mov     _map_os_w, %edx
        movb    $0, _map_os_xneg
        test    %eax, %eax
        jge     1f
        cmp     _map_os_xmin, %eax
        jl      2f
        movb    $1, _map_os_xneg
1:      ret
2:      mov     $0xc0000000, %edx        /* x - reg >= 0: the jge fails it */
        ret

        .globl  _map_os_y
_map_os_y:
        cmpb    $0, _map_os_xneg
        je      1f
        cmp     $480, %eax
        jge     1f
        cmp     $0x80000000, %eax       /* always "greater or equal": off screen */
        ret
1:      cmp     _map_os_h, %eax
        ret

/* Replaces `mov leftEdge, %ax` (after `xor eax, eax`) in Ethereal::DrawDeathRay
 * and DrawZoneBeam, which add leftEdge to the x they get to address WScreen
 * (setup_vecs) and the refresh blocks. In a strip pass that x already
 * includes map_strip_dx (= leftEdge), so ax = leftEdge - map_strip_dx. */
        .globl  _map_view_left_ax
_map_view_left_ax:
        push    %edx
        mov     _map_left_edge_ptr, %edx
        mov     (%edx), %ax
        sub     _map_strip_dx, %ax
        pop     %edx
        ret

        .globl  _map_stub_draw_sel
_map_stub_draw_sel:                     /* StaticSetZones, md+0x37 thing */
        movswl  0x11d1(%ebp), %edx
        add     _map_strip_dx, %edx
        jmp     *0x24(%ecx)

/* The map sprite pool (MapDisplay::bucketThings, 256 x 10 bytes at md+0x3b)
 * moved to map_pool (mapsprites.c). The md-relative base is a short
 * displacement in each place, so these replace it together with the
 * instructions around it (called; esp is 4 lower than in the original). */
        .globl  _map_pool_a
_map_pool_a:                            /* lea 0x3b(edx),esi; mov bx,0x11bb(edx) */
        mov     %bx, 0x11bb(%edx)
        mov     _map_pool, %esi
        ret
        .globl  _map_pool_b
_map_pool_b:                            /* mov 8(esp),ecx; mov 0x14(esp),eax; add $0x3b,ecx */
        mov     0x18(%esp), %eax
        mov     _map_pool, %ecx
        ret
        .globl  _map_pool_c
_map_pool_c:                            /* mov 8(esp),eax; add $0x3b,eax */
        mov     _map_pool, %eax
        ret
        .globl  _map_pool_d
_map_pool_d:                            /* lea 0x3b(ebp),eax; mov eax,0xc(esp) */
        mov     _map_pool, %eax
        mov     %eax, 0x10(%esp)
        ret
        .globl  _map_pool_e
_map_pool_e:                            /* mov esi,eax; add $0x3b,eax; mov eax,(esp) */
        mov     _map_pool, %eax
        mov     %eax, 4(%esp)
        ret
        WC_THUNK vid_blit0, 4
        WC_THUNK vid_blit1, 4
        WC_THUNK vid_blit2, 4
        WC_THUNK vid_blit3, 4
        WC_THUNK vid_blit4, 4

        /* setup_vecs (0xd8963): four register arguments plus the window
         * height on the stack, `ret 4`, preserves every register. */
        .globl  _wct_vid_setup_vecs
_wct_vid_setup_vecs:
        push    %eax
        push    %ecx
        push    %edx
        pushl   12(%esp)                /* caller's return address */
        pushl   20(%esp)                /* window_height */
        push    %ecx
        push    %ebx
        push    %edx
        push    %eax
        cld
        call    _vid_setup_vecs
        add     $24, %esp
        pop     %edx
        pop     %ecx
        pop     %eax
        ret     $4

        /* memory pools (mem.c) */
        WC_THUNK mem_setup_pools, 0

        /* functions rewritten in EngineRewrite (er_hooks.c) */
        WC_THUNK er_DrawSingleColumn, 3
        WC_THUNK er_DrawRefreshColumns, 1
        WC_THUNK er_MapDraw, 1
        WC_THUNK er_FragCopy, 1
        WC_THUNK er_RefreshFromBScreen, 1
        WC_THUNK er_ScrollHandler, 1
        WC_THUNK er_DrawTopRow, 2
        WC_THUNK er_DrawBottomRow, 2
        WC_THUNK er_DrawLeftColumn, 2
        WC_THUNK er_DrawRightColumn, 2
        WC_THUNK er_RegisterPoint, 3
        WC_THUNK er_FillRefreshColumns, 3
        WC_THUNK er_RadarDot, 3
        WC_THUNK pathfind_physics, 1

        /* movie options (movie.c) */
        WC_THUNK movie_play, 4



        /* distant sounds (sound.c) */
        WC_THUNK snd_vol, 2
        WC_THUNK snd_vol_update, 3
        /* replaces the call of the game's sample start (0x90fe0: EAX source,
         * EDX id, EBX volume, ECX pan, 3 stack arguments it pops) in the
         * sound manager, with ESI the request and EBP the manager: the
         * volume becomes the distance volume, then the started sample gets
         * its low-pass */
        .globl  _wct_snd_start
_wct_snd_start:
        push    %eax
        push    %ecx
        push    %edx
        push    %ebp
        push    %esi
        push    %ebx
        cld
        call    _snd_start_vol
        add     $12, %esp
        mov     %eax, %ebx
        pop     %edx
        pop     %ecx
        pop     %eax
        pushl   12(%esp)
        pushl   12(%esp)
        pushl   12(%esp)
        call    *_snd_play_fn
        push    %eax
        push    %ecx
        push    %edx
        push    %eax
        push    %esi
        cld
        call    _snd_started
        add     $8, %esp
        pop     %edx
        pop     %ecx
        pop     %eax
        ret     $12

/* gamefix.c: the map action's busy test at 0x5d474 (jumped to, not called):
 * esi = the map action object. Back to 0x5d47d (the picked row counts) or
 * 0x5d481 (it does not); all registers kept. */
        .globl  _gf_plant_busy_thunk
_gf_plant_busy_thunk:
        push    %eax
        push    %ecx
        push    %edx
        push    %esi
        cld
        call    _gamefix_plant_busy
        add     $4, %esp
        test    %eax, %eax
        pop     %edx
        pop     %ecx
        pop     %eax
        jnz     1f
        jmp     *_gf_plant_idle_ret
1:      jmp     *_gf_plant_busy_ret

/* gamefix.c: 0x2d8c9 in the map action chooser (jumped to), eax = the
 * specialist: on to 0x2d8df (action 6) or 0x2db45 (none); registers kept. */
        .globl  _gf_rezone_thunk
_gf_rezone_thunk:
        push    %eax
        push    %ecx
        push    %edx
        push    %eax
        cld
        call    _gamefix_rezone
        add     $4, %esp
        test    %eax, %eax
        pop     %edx
        pop     %ecx
        pop     %eax
        jnz     1f
        jmp     *_gf_rezone_ok_ret
1:      jmp     *_gf_rezone_no_ret

/* gamefix.c: 0xffd8 in the list click handler (jumped to), esi = the
 * list: eax = -1 and on to 0xffdd (unpick the row), or out by 0x10204;
 * 2 = on to 0xffdd with eax kept (Shift: the row picked again). */
        .globl  _gf_ownrow_thunk
_gf_ownrow_thunk:
        push    %eax
        push    %ecx
        push    %edx
        push    %esi
        cld
        call    _gamefix_own_row
        add     $4, %esp
        cmp     $2, %eax
        je      2f
        test    %eax, %eax
        pop     %edx
        pop     %ecx
        pop     %eax
        jnz     1f
        mov     $0xffffffff, %eax
        jmp     *_gf_ownrow_back
1:      jmp     *_gf_ownrow_skip
2:      pop     %edx            /* 2: the row stays picked (eax = it): armed again */
        pop     %ecx
        pop     %eax
        jmp     *_gf_ownrow_back

/* gamefix.c: 0x276ec in the shield's scan (jumped to), esi = an effect
 * crossing the shield's edge: a dragged plant (+0x45 EF_DRAGWOODDISK 0x24,
 * EF_DRAGTREE 0x43) is let alone (on to 0x27514, the next thing); the rest
 * runs the 8 bytes replaced and goes on at 0x276f4. */
        .globl  _gf_shield_drag_thunk
_gf_shield_drag_thunk:
        cmpb    $0x24, 0x45(%esi)
        je      1f
        cmpb    $0x43, 0x45(%esi)
        je      1f
        mov     0x23(%esi), %edx
        mov     %esi, %eax
        mov     %esi, -0x18(%ebp)
        jmp     *_gf_shield_drag_back
1:      jmp     *_gf_shield_drag_skip

/* gamefix.c: the level byte (player +0x6e7, eax = the player's offset from
 * the first player, or the player) stays in range. The cheat's S on the
 * mission screen (0x7a74 incb, 0x7a5f decb, both on to 0x7a7a) keeps it in
 * the campaign's 0..23: 24 levels, 24 is only the byte after the last win
 * (0x62490 then plays the ending). The in-level raise packet (0x66c2c incb
 * 0x6e7(%eax), on to 0x66c32) stops at 24, the computer players' cap
 * (0x61cb4). */
        .globl  _gf_levup_thunk, _gf_levdown_thunk, _gf_techup_thunk
_gf_levup_thunk:
        push    %edx
        mov     _gf_level_byte, %edx
        cmpb    $23, (%edx,%eax)
        jge     1f
        incb    (%edx,%eax)
1:      pop     %edx
        jmp     *_gf_level_back
_gf_levdown_thunk:
        push    %edx
        mov     _gf_level_byte, %edx
        cmpb    $0, (%edx,%eax)
        jle     1f
        decb    (%edx,%eax)
1:      pop     %edx
        jmp     *_gf_level_back
_gf_techup_thunk:
        cmpb    $24, 0x6e7(%eax)
        jge     1f
        incb    0x6e7(%eax)
1:      jmp     *_gf_techup_back

/* techlevel.c: Game::Save wrap, and the win's store at 0x623a1 (mov %dh,
 * 0x18123(%eax), eax = the local player's offset): while a level runs the
 * byte is the tech level, so the next level is the campaign level + 1. */
        WC_THUNK techlevel_save, 4
        .globl  _gf_win_thunk
_gf_win_thunk:
        cmpl    $0, _tech_active
        je      1f
        mov     _tech_campaign, %dh
        inc     %dh
        mov     %dh, _tech_campaign
1:      push    %ecx
        mov     _tech_level_byte, %ecx
        mov     %dh, (%ecx,%eax)
        pop     %ecx
        jmp     *_tech_win_back
        WC_THUNK buildkeys_labupd, 4
        WC_THUNK queue_lab_draw, 4
        WC_THUNK zoom_pause_clock, 4

/* balance.c: Plant::Update's seeding test at 0x47312 (test %edx,%edx; jne
 * 0x475a0; edx = age % seedTime, edi = the plant, ebp = its species):
 * when it would seed, balance_plant_seed decides; all registers kept. */
        .globl  _gf_plant_seed_thunk
_gf_plant_seed_thunk:
        test    %edx, %edx
        jnz     2f
        push    %eax
        push    %ecx
        push    %edx
        cld
        push    %ebp
        push    %edi
        call    _balance_plant_seed
        add     $8, %esp
        test    %eax, %eax
        pop     %edx
        pop     %ecx
        pop     %eax
        jz      2f
        jmp     *_bal_seed_go
2:      jmp     *_bal_seed_skip

/* queue.c: Shift + click on a busy specialist. Each thunk is jumped to,
 * calls its C test with eax and goes on to <name>_a (0) or <name>_b (else);
 * registers kept. */
        .macro QUEUE_JUMP name
        .globl  _\name
_\name:
        push    %eax
        push    %ecx
        push    %edx
        push    %eax
        cld
        call    _\name\()_c
        add     $4, %esp
        test    %eax, %eax
        pop     %edx
        pop     %ecx
        pop     %eax
        jnz     1f
        jmp     *_\name\()_a
1:      jmp     *_\name\()_b
        .endm
        QUEUE_JUMP qj_hover        /* 0x68ef4: 0 pick the thing (0x690b8), else v1.1's Shift test (0x68f0a) */
        QUEUE_JUMP qj_footprint    /* 0x5d32e: 0 show the footprint (0x5d337), else not (0x5d369) */
        QUEUE_JUMP qj_engineer     /* 0x2d65d: 0 build action (0x2d672), else none (0x2db45) */
        QUEUE_JUMP qj_ghost        /* 0x5c4d2: 0 draw the ghost at the pointer (0x5c4df), else not (0x5c76b) */
