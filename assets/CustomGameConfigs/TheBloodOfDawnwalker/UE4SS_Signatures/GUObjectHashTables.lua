-- FUObjectHashTables::Get() for The Blood of Dawnwalker
-- (Dawnwalker.exe, UE 5.5.4-271441+dw1-pc-271441-shipping-Patch4-all, Steam build 2026-11-17).
-- Static address 0x1411D9A84 (returns &FUObjectHashTables at 0x14A4FC288, stock 5.5 layout 0x268 bytes;
-- verified in FUObjectHashTables::FUObjectHashTables 0x14229E1F4 and ~FUObjectHashTables 0x143DD84C0).
-- PatternSleuth's built-in scan misses it because the constructor is called out-of-line (call 0x14229E1F4)
-- rather than inlined into FUObjectHashTables::Get().
-- Anchor: call FUObjectHashTables::Get at 0x1410F3AFB inside 0x1410F3ABC (unique across all executable
-- sections):
--   call FUObjectHashTables::Get; mov r8b, [bIsAsyncLoading]; xor r12d, r12d; mov rdi, rax;
--   nop; test r8b, r8b; jnz ...; mov rcx, rdi
-- Decode rel32 call target and verify its first 8 prologue bytes (sub rsp, 28h; mov rax, gs:[58h]).
local PROLOGUE_INT32_0 = 0x28EC8348 -- 48 83 EC 28
local PROLOGUE_INT32_4 = 0x048B4865 -- 65 48 8B 04

function Register()
    return "E8 ?? ?? ?? ?? 44 8A 05 ?? ?? ?? ?? 45 33 E4 48 8B F8 90 45 84 C0 0F 85 ?? ?? ?? ?? 48 8B CF"
end

function OnMatchFound(MatchAddress)
    local Target = MatchAddress + 5 + DerefToInt32(MatchAddress + 1)
    if DerefToInt32(Target) ~= PROLOGUE_INT32_0 or DerefToInt32(Target + 4) ~= PROLOGUE_INT32_4 then
        print("[GUObjectHashTables.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return Target
end
