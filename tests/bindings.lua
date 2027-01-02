local function loadBinds(data)
  local result = {}
  local function bind(key, label, cmd) result[key] = cmd end
  local env = setmetatable({
    io = {open = function() return data and {read = function() return data end, close = function() end} end},
    o = {bind = bind, rebind = bind},
  }, {__index = _G})
  assert(loadfile("share/hum-bindings.lua", "t", env))()
  return result
end
local keys = loadBinds(nil)
assert(keys["SUPER + SHIFT + M"]:match("hum expand$"))
assert(keys["SUPER + SHIFT + CTRL + M"]:match("hum toggle$"))
keys = loadBinds([[{"toggleKey": "SUPER+CTRL+F9", "expandKey":"SHIFT+ALT+Z"}]])
assert(keys["SHIFT + ALT + Z"]:match("hum expand$"))
assert(keys["SUPER + CTRL + F9"]:match("hum toggle$"))
assert(keys["SUPER + SHIFT + M"] == nil)
for _, val in ipairs({"SUPER+M;bad", "M", "SUPER+F25", "SUPER+SUPER+F1", "SUPER+SHIFT+M"}) do
  keys = loadBinds('{"toggleKey":"' .. val .. '"}')
  assert(keys["SUPER + SHIFT + CTRL + M"]:match("hum toggle$"))
end
assert(loadBinds(nil)["SUPER + SHIFT + L"]:match("hum like$"))
assert(loadBinds('{"likeKey": "CTRL+ALT+F8"}')["CTRL + ALT + F8"]:match("hum like$"))
assert(loadBinds('{"likeKey": ""}')["SUPER + SHIFT + L"] == nil)
assert(loadBinds('{"expandKey": "SUPER+SHIFT+L"}')["SUPER + SHIFT + L"]:match("hum expand$"))
print("HUM shortcuts OK")
