-- UTF-16 length/encoding scan in FName(wchar_t const*, EFindName).
function Register()
    return "0F B7 02 31 C9 49 89 D1 66 85 C0 74 ?? 0F B7 C0 09 C1 41 0F B7 41 ?? 49 83 C1 02 66 85 C0"
end

function OnMatchFound(address)
    local entry = address - 0x2C
    if DerefToInt32(entry) ~= 0x57565641 then
        return 0
    end
    if DerefToInt32(entry + 4) ~= -0x137EB7AD then
        return 0
    end
    return entry
end