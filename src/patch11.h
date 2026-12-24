/* The official 1.1 patch, applied without running it (patch11.c). */
#pragma once
#include <stddef.h>
#include <wchar.h>

/* Applies the patch in patch_file (Gwp.exe, gwpatch1.exe or a zip holding
 * one) to the game folder dir. 0 on success; msg says what happened. */
int patch11_apply(const char *dir, const wchar_t *patch_file, char *msg, size_t msg_n);

/* Clears the read-only flag of every file under the game folder dir (one
 * with GW.EXE). Returns the number of files changed. */
int game_clear_readonly(const char *dir);
