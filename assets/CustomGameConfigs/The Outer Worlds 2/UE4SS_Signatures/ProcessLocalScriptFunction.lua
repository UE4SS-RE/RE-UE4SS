-- UObject::ProcessLocalScriptFunction for The Outer Worlds 2
-- (TheOuterWorlds2-Win64-Shipping.exe, UE 5.4.4-3272562+++Arkansas+release-2.1.0.0).
-- PGO splits CallRemoteFunction out of ProcessInternal (0x141013258) into a cold block, leaving only
-- two calls in the hot body (GetFunctionCallspace and ProcessLocalScriptFunction at 0x141011C10).
-- UE4SS's built-in 3rd-call heuristic overshoots past retn and hooks FBoolProperty::StaticClass (0x1410133D4).
-- Anchor: FFrame::Code/Node load, EX_Return (0x04) check, and bAbortingExecution (+0xA1) check at +0x1E
-- (static 0x141011C2E, unique in .text). Step back 0x1E and verify the first 8 prologue bytes
-- (mov [rsp+8], rbx; mov [rsp+20h], rsi) so a stale match fails safely.
local OFFSET_TO_FUNCTION_START = 0x1E
local PROLOGUE_INT32_0 = 0x245C8948 -- 48 89 5C 24
local PROLOGUE_INT32_4 = 0x74894808 -- 08 48 89 74

function Register()
    return "48 8B 42 20 49 8B F8 48 8B 72 10 48 8B DA 80 38 04 74 ?? 48 8B C8 80 BB A1 00 00 00 00"
end

function OnMatchFound(MatchAddress)
    local FunctionStart = MatchAddress - OFFSET_TO_FUNCTION_START
    if DerefToInt32(FunctionStart) ~= PROLOGUE_INT32_0 or DerefToInt32(FunctionStart + 4) ~= PROLOGUE_INT32_4 then
        print("[ProcessLocalScriptFunction.lua] prologue mismatch, signature needs updating\n")
        return nil
    end
    return FunctionStart
end
