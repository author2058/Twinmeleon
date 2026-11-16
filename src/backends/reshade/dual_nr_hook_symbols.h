#pragma once
// Preserve the source module's original hook-library ownership inside the
// single DLL. Core diagnostics may uninitialize their own library at runtime.
#define MH_Initialize TwmnDual_MH_Initialize
#define MH_Uninitialize TwmnDual_MH_Uninitialize
#define MH_CreateHook TwmnDual_MH_CreateHook
#define MH_CreateHookApi TwmnDual_MH_CreateHookApi
#define MH_CreateHookApiEx TwmnDual_MH_CreateHookApiEx
#define MH_RemoveHook TwmnDual_MH_RemoveHook
#define MH_EnableHook TwmnDual_MH_EnableHook
#define MH_DisableHook TwmnDual_MH_DisableHook
#define MH_QueueEnableHook TwmnDual_MH_QueueEnableHook
#define MH_QueueDisableHook TwmnDual_MH_QueueDisableHook
#define MH_ApplyQueued TwmnDual_MH_ApplyQueued
#define MH_StatusToString TwmnDual_MH_StatusToString
#define InitializeBuffer TwmnDual_InitializeBuffer
#define UninitializeBuffer TwmnDual_UninitializeBuffer
#define AllocateBuffer TwmnDual_AllocateBuffer
#define FreeBuffer TwmnDual_FreeBuffer
#define IsExecutableAddress TwmnDual_IsExecutableAddress
#define CreateTrampolineFunction TwmnDual_CreateTrampolineFunction
#define hde64_disasm TwmnDual_hde64_disasm
#define hde64_table TwmnDual_hde64_table
#define g_isLocked TwmnDual_g_isLocked
#define g_hHeap TwmnDual_g_hHeap
#define g_hooks TwmnDual_g_hooks
#define g_pMemoryBlocks TwmnDual_g_pMemoryBlocks
