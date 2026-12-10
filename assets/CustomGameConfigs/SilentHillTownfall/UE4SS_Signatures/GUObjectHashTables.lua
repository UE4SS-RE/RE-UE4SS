-- FUObjectHashTables::Get() for Silent Hill: Townfall (Townfall-Win64-Shipping.exe, UE 5.6, 173128704 bytes).
-- Static address 0x14119CDD4 (size 0x30; returns &FUObjectHashTables, stock 5.6 layout 0x268 bytes;
-- PDB symbol ?Get@FUObjectHashTables@@SAAEAV1@XZ).
-- MSVC PGO splits the one-time init path into a cold chunk (0x143E54CDA), so PatternSleuth's built-in scan misses it.
-- Anchor: unique call site at 0x14119C637 inside HashObject (0x14119C60C, unique across all executable segments):
--   call FUObjectHashTables::Get; mov dl, ...; mov r13, rax; nop; test dl, dl; jz ...;
--   call ...; test al, al; jz ...; mov edi, r12d; jmp ...; mov rcx, r13; ...; lea rsi, [r13+28h]
-- Decode rel32 call target and verify its first 8 bytes (sub rsp, 28h; mov rax, gs:[58h]).
local PROLOGUE_INT32_0 = 0x28EC8348 -- 48 83 EC 28
local PROLOGUE_INT32_4 = 0x048B4865 -- 65 48 8B 04

function Register()
    return "E8 ?? ?? ?? ?? 8A 15 ?? ?? ?? ?? 4C 8B E8 90 84 D2 74 ?? E8 ?? ?? ?? ?? 84 C0 74 ?? 41 8B FC EB ?? 49 8B CD 49 8B FD FF 15 ?? ?? ?? ?? 44 0F B7 DB 49 8D 75 28"
end

function OnMatchFound(MatchAddress)
    local Target = MatchAddress + 5 + DerefToInt32(MatchAddress + 1)
    if DerefToInt32(Target) ~= PROLOGUE_INT32_0 or DerefToInt32(Target + 4) ~= PROLOGUE_INT32_4 then
        print("[GUObjectHashTables.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return Target
end
