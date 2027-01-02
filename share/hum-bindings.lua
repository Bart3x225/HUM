-- HUM begin
do
  local home = os.getenv("HOME")
  local config = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")
  local file = io.open(config .. "/hum/config.json", "r")
  local raw = file and file:read(16384) or ""
  if file then file:close() end
  local function chord(field, fallback)
    local value = raw:match('"' .. field .. '"%s*:%s*"([A-Z0-9+]+)"') or fallback
    local key = value
    for _, mod in ipairs({"SUPER", "SHIFT", "CTRL", "ALT"}) do
      key = key:gsub("^" .. mod .. "%+", "")
    end
    if key == value or value == "SHIFT+" .. key then return fallback end
    if key:match("^[A-Z0-9]$") or key:match("^F[1-9]$") or key:match("^F1%d$") or key:match("^F2[0-4]$") then
      return value
    end
    return fallback
  end
  local expand = chord("expandKey", "SUPER+SHIFT+M")
  local toggle = chord("toggleKey", "SUPER+SHIFT+CTRL+M")
  if expand == toggle then expand, toggle = "SUPER+SHIFT+M", "SUPER+SHIFT+CTRL+M" end
  -- An empty one is turned off.
  local like = not raw:match('"likeKey"%s*:%s*""') and chord("likeKey", "SUPER+SHIFT+L")
  if like == expand or like == toggle then like = nil end
  local function bind(combo, title, action)
    local register = combo == "SUPER+SHIFT+M" and o.rebind or o.bind
    register((combo:gsub("%+", " + ")), title, home .. "/.local/bin/hum " .. action)
  end
  bind(expand, "HUM: rozwiń / zwiń", "expand")
  bind(toggle, "HUM: pokaż / ukryj", "toggle")
  if like then bind(like, "HUM: polub utwór", "like") end
end
-- HUM end
