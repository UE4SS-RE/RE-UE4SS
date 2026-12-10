-- GUObjectArray for Avowed (Avowed-Win64-Shipping.exe, UE 5.3.2, 195299448 bytes).
-- Static address 0x14B5BE398 (stock 5.3 FUObjectArray layout 0xB8 bytes; ObjObjects +0x10 has 10372 xrefs,
-- NumElements +0x24 has 8689 xrefs; FUObjectItem stride is 0x14 bytes, configured in MemberVariableLayout.ini).
-- Anchor: unique call site at 0x1405C374C across all executable segments.
function Register()
    return "C7 44 24 20 00 00 00 00 48 8D 0D ?? ?? ?? ?? 48 89 F2 41 B9 FF FF FF FF E8"
end

function OnMatchFound(MatchAddress)
    local LeaInstr = MatchAddress + 8
    local NextInstr = LeaInstr + 0x7
    local Offset = LeaInstr + 0x3
    local GUObjectArrayAddress = NextInstr + DerefToInt32(Offset)
    return GUObjectArrayAddress
end
