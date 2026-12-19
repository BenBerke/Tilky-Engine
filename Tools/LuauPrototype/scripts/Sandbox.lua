-- What each VM lets a script do. "allowed" in one and "refused" in the other is
-- a difference the switch makes.
local function try(what, action)
    local ok, message = pcall(action)
    print((ok and "allowed  " or "refused  ") .. what .. (ok and "" or "   (" .. tostring(message) .. ")"))
end

function Start()
    try("v.x = 5 on a local Vector3", function() local v = Vector3(1, 2, 3) v.x = 5 end)
    try("transform.position.y = 5", function() entity.transform.position.y = 5 end)
    try("calling dofile", function() if dofile == nil then error("there is no dofile", 0) end end)
    try("calling load", function() if load == nil then error("there is no load", 0) end end)
    try("replacing math.floor", function() math.floor = math.floor end)
    print("math.atan(1, -1) =", math.atan(1, -1), "(2.356 is right)")
end
