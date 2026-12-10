-- FUObjectHashTables::Get() for Avowed (Avowed-Win64-Shipping.exe, UE 5.3.2, 195299448 bytes).
-- Static address 0x140466310 (returns &FUObjectHashTables at 0x14B5BDF90, stock 5.3 layout 0x260 bytes;
-- verified in constructor 0x1400920F0 with init guard dword_14B5BE1F0 at +0x260).
-- Clang inlines FUObjectHashTables::Get() into most callers and uses Clang TLS guard codegen, so
-- PatternSleuth's built-in scan misses it.
-- Anchor: unique call site at 0x14803CCFF (inside 0x14803CC00, unique across all executable segments):
--   mov rbp, rdx; call FUObjectHashTables::Get; mov rbx, rax; cmp bIsAsyncLoading, 0; jz ...;
--   cmp byte_14B4DF018, 0; jz ...; mov eax, TlsIndex; mov rcx, gs:[58h]; mov rax, [rcx+rax*8];
--   cmp dword ptr [rax+0B60h], 2
-- Decode rel32 call target and verify its prologue (sub rsp, 28h) and TLS load (+0x10: mov rdx, gs:[58h]).
local PROLOGUE_INT32_0 = 0x28EC8348 -- 48 83 EC 28
local TLS_LOAD_INT32_10 = 0x148B4865 -- 65 48 8B 14

function Register()
    return "48 89 D5 E8 ?? ?? ?? ?? 48 89 C3 80 3D ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? 80 3D ?? ?? ?? ?? 00 74 ?? 8B 05 ?? ?? ?? ?? 65 48 8B 0C 25 58 00 00 00 48 8B 04 C1 83 B8 60 0B 00 00 02"
end

function OnMatchFound(MatchAddress)
    local CallInstr = MatchAddress + 3
    local Target = CallInstr + 5 + DerefToInt32(CallInstr + 1)
    if DerefToInt32(Target) ~= PROLOGUE_INT32_0 or DerefToInt32(Target + 0x10) ~= TLS_LOAD_INT32_10 then
        print("[GUObjectHashTables.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return Target
end
