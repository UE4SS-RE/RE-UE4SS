-- FUObjectHashTables::Get() for The Outer Worlds 2
-- (TheOuterWorlds2-Win64-Shipping.exe, UE 5.4.4-3272562+++Arkansas+release-2.1.0.0).
-- Static address 0x141000978 (returns &FUObjectHashTables at 0x14A648608, stock 5.4 layout 0x268 bytes;
-- verified in FUObjectHashTables::FUObjectHashTables 0x141C78FF0). PGO splits the first-use init into a
-- cold chunk, so PatternSleuth's built-in scan misses it.
-- Anchor: HashObject (0x141003374) call site at 0x1410033BB (unique in .text):
--   call FUObjectHashTables::Get; cmp bIsAsyncLoading, bl; mov r14, rax; jnz cold;
--   mov rcx, r14; mov rbx, r14; call EnterCriticalSection; movzx edx, r15w
-- Decode rel32 call target and verify its first 8 prologue bytes (sub rsp, 28h; mov rax, gs:[58h]).
local PROLOGUE_INT32_0 = 0x28EC8348 -- 48 83 EC 28
local PROLOGUE_INT32_4 = 0x048B4865 -- 65 48 8B 04

function Register()
    return "E8 ?? ?? ?? ?? 38 1D ?? ?? ?? ?? 4C 8B F0 0F 85 ?? ?? ?? ?? 49 8B CE 49 8B DE FF 15 ?? ?? ?? ?? 41 0F B7 D7"
end

function OnMatchFound(MatchAddress)
    local Target = MatchAddress + 5 + DerefToInt32(MatchAddress + 1)
    if DerefToInt32(Target) ~= PROLOGUE_INT32_0 or DerefToInt32(Target + 4) ~= PROLOGUE_INT32_4 then
        print("[GUObjectHashTables.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return Target
end
