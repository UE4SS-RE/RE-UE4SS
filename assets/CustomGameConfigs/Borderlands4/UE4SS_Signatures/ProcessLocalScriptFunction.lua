function Register()
    return "40 F6 C5 02 74 ?? 48 89 FA 49 89 F0 48 83 C4 30 5B 5D 5F 5E 41 5E E9 ?? ?? ?? ?? 4C 8B 47 28 4C 8B 8F 80 00 00 00"
end

function OnMatchFound(address)
    local target = address + 27 + DerefToInt32(address + 23)
    if DerefToInt32(target) ~= 0x56415741 then return 0 end
    if DerefToInt32(target + 4) ~= 0x54415541 then return 0 end
    -- FFrame::Code read, EX_Return (04), then EX_Nothing (0B).
    if DerefToInt32(target + 0x3E) ~= 0x20428B48 then return 0 end
    if DerefToInt32(target + 0x42) ~= 0x0F043880 then return 0 end
    if DerefToInt32(target + 0x271) ~= 0x0B017880 then return 0 end
    return target
end