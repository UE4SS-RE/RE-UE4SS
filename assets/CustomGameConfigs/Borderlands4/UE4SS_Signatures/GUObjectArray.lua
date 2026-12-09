-- UObjectBaseShutdown passes the singleton to ShutdownUObjectArray.
function Register()
    return "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? C7 05 ?? ?? ?? ?? FF FF FF FF C6 05 ?? ?? ?? ?? 00 48 83 C4 ?? C3"
end

function OnMatchFound(address)
    local shutdown = address + 12 + DerefToInt32(address + 8)
    if DerefToInt32(shutdown) ~= 0x48535756 then
        return 0
    end
    if DerefToInt32(shutdown + 7) ~= 0x48CE8948 then
        return 0
    end
    return address + 7 + DerefToInt32(address + 3)
end