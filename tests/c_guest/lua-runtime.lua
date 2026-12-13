assert(_VERSION == "Lua 5.4" and arg[1] == "xenarch")

local function fibonacci(n)
    if n < 2 then return n end
    return fibonacci(n - 1) + fibonacci(n - 2)
end

local entries = {}
for i = 30, 1, -1 do
    entries[#entries + 1] = {key = i, value = (i * i) & 255}
end
table.sort(entries, function(a, b) return a.key < b.key end)
local total = 0
for i, item in ipairs(entries) do
    assert(i == item.key)
    total = total + item.value
end
assert(fibonacci(12) == 144 and total == 2799)
print("recursion", fibonacci(12), "table", total)

local text = ("Lua:abc-42"):lower():match("%a+:%a+%-(%d+)")
assert(tonumber(text) == 42 and utf8.len("café") == 4)
local packed = string.pack("<I4", 0x12345678)
assert(string.unpack("<I4", packed) == 0x12345678)
local task = coroutine.create(function() coroutine.yield("yielded"); return "done" end)
local ok, yielded = coroutine.resume(task)
assert(ok and yielded == "yielded")
local resumed, done = coroutine.resume(task)
assert(resumed and done == "done")
assert(load("return 21 * 2", "chunk", "t")() == 42)
assert(not pcall(function() error("controlled") end))
print("strings and coroutines", text, done)

local input = assert(io.open("fixture.txt", "r"))
assert(input:read("l") == "staged input")
assert(input:seek("set", 0) == 0 and input:read("a") == "staged input\nsecond line\n")
assert(input:close())
assert(io.open("missing.txt", "r") == nil)
assert(loadfile("module.lua", "t")() == "staged module")
assert(package.loadlib("fixture.txt", "luaopen_fixture") == nil)
print("staged files ok")

collectgarbage("stop")
local heap = {}
for i = 1, 900 do heap[i] = {i, tostring(i), string.rep("x", 90)} end
assert(heap[900][1] == 900 and #heap[900][3] == 90)
heap = nil
collectgarbage("restart")
collectgarbage("collect")
print("allocation and collection ok")
