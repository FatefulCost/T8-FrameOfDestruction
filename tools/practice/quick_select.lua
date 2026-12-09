-- Run in Cheat Engine's Lua Engine with Tekken Practice > Quick Select open,
-- before opening the portrait grid or confirming the player's panel.
-- dofile([[C:\path\to\tools\practice\quick_select.lua]])
-- practiceSelectSlot(10, 6, 28) -- from Jin (slot 10, char_id 6) to Victor
function practiceSelectSlot(currentSlot, currentId, targetSlot)
    assert(math.type(targetSlot) == "integer" and targetSlot >= 0 and targetSlot <= 42,
        "Expected a zero-based roster slot (0..42)")
    local pid = getProcessIDFromProcessName("Polaris-Win64-Shipping.exe")
    assert(pid and pid ~= 0 and getOpenedProcessID() == pid, "Attach CE to TEKKEN 8")
    local base = getAddress("Polaris-Win64-Shipping.exe")
    local pe = base + readInteger(base + 0x3c)
    assert(readInteger(pe + 8) == 0x6af749a0 and readInteger(pe + 0x50) == 0xa79b000,
        "Expected build 3.03.02")
    local vtable = base + 0x85d80e0
    local pattern = {}
    for i = 0, 7 do pattern[#pattern + 1] = ("%02X"):format((vtable >> (8*i)) & 255) end
    local found = AOBScan(table.concat(pattern, " "), "+W-X-C", 1, "10")
    assert(found, "No Quick Select object found")
    local candidates = {}
    for i = 0, found.Count - 1 do
        local p = tonumber(found[i], 16)
        if readInteger(p + 0x190) == currentSlot and readInteger(p + 0x1c4) == currentId
            and readInteger(p + 0x1c8) == currentId then candidates[#candidates+1] = p end
    end
    found.destroy()
    assert(#candidates == 1, "Expected exactly one matching Quick Select object")
    local field = candidates[1] + 0x190
    assert(readPointer(candidates[1]) == vtable and readInteger(field) == currentSlot)
    assert(writeInteger(field, targetSlot) and readInteger(field) == targetSlot)
    return ("Slot %d staged. Confirm the player and CPU panels."):format(targetSlot)
end
