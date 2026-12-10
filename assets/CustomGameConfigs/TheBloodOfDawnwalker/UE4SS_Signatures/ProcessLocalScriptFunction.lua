-- UObject::ProcessLocalScriptFunction for The Blood of Dawnwalker
-- (Dawnwalker.exe, UE 5.5.4-271441+dw1-pc-271441-shipping-Patch4-all, Steam build 2026-11-17).
-- Static address 0x1411B7B68 (unique across all executable sections).
-- UObject::ProcessInternal (0x141A2B9A4) inlines ProcessLocalScriptFunction, so UE4SS's built-in
-- 3rd-call heuristic does not resolve it. Anchors on prologue + FFrame::Node/Code load + EX_Return (0x04).
function Register()
    return "48 89 5C 24 08 48 89 74 24 20 57 48 83 EC 70 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 60 48 8B 72 10 49 8B F8 48 8B 42 20 48 8B DA 80 38 04"
end

function OnMatchFound(MatchAddress)
    return MatchAddress
end
