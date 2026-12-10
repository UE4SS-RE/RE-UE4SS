-- GNatives for Avowed (Avowed-Win64-Shipping.exe, UE 5.3.2, 195299448 bytes).
-- Static address 0x14B5BC880 (23828 xrefs in .text; indexed directly by bytecode opcode in
-- UObject::ProcessLocalScriptFunction 0x147D0AC70 and UObject::ProcessInternal 0x147D0AFC0).
-- Anchor: unique FFrame::Node/Code + EX_Return (0x04) + lea r15, [GNatives] sequence inside
-- ProcessLocalScriptFunction at 0x147D0AC83 (unique across all executable segments).
function Register()
    return "48 8B 5A 10 48 8B 42 20 80 38 04 74 ?? 4C 8D 3D ?? ?? ?? ?? 4C 8D 25 ?? ?? ?? ?? 4C 8D 74 24 20"
end

function OnMatchFound(MatchAddress)
    local LeaInstr = MatchAddress + 0x0D
    local NextInstr = LeaInstr + 0x7
    local GNativesAddress = NextInstr + DerefToInt32(LeaInstr + 0x3)
    return GNativesAddress
end
