-- UObject::ProcessLocalScriptFunction for Serpent's Gaze
-- (NinjaGarden-Win64-Shipping.exe, UE 5.8; SHA-256
-- 51abb2abe19ea1ded54814114bd593932d66501d4e3845cadfc701d03781ff45).
-- UE4SS's built-in third-call heuristic in ProcessInternal resolves to a helper
-- at 0x14150A790 instead of the Blueprint bytecode interpreter, then detours
-- that helper with the ProcessLocalScriptFunction ABI and crashes on startup.
--
-- Anchor: FFrame::Code (+0x20) load, then the FFrame::Node (+0x10) load and
-- GNatives dispatch-table setup at +0x1F (static 0x1415FD77F, unique in the
-- executable). Step back and verify the first eight prologue bytes so a stale
-- match fails safely.
local OFFSET_TO_FUNCTION_START = 0x1F
local PROLOGUE_INT32_0 = 0x245C8948 -- 48 89 5C 24
local PROLOGUE_INT32_4 = 0x57565520 -- 20 55 56 57

function Register()
    return "48 8B 42 20 4C 8D 7A 18 48 8B 6A 10 4C 8D 25 ?? ?? ?? ??"
end

function OnMatchFound(MatchAddress)
    local FunctionStart = MatchAddress - OFFSET_TO_FUNCTION_START
    if DerefToInt32(FunctionStart) ~= PROLOGUE_INT32_0 or DerefToInt32(FunctionStart + 4) ~= PROLOGUE_INT32_4 then
        print("[ProcessLocalScriptFunction.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return FunctionStart
end
