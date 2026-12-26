-- A class whose objects the script makes itself. Their `entity` is what the script puts there, and what looks like the
-- engine's calls is called by the script, with arguments of its own.
local Box = {}
Box.__index = Box

function Box.new(hp) return setmetatable({ entity = { hp = hp }, lid = { open = false } }, Box) end
function Box:health() return self.entity.hp end
function Box:start(options) self.width = options and options.width end
function Box:Start() return self:health() end
function Box:on_hit(other) self.last = other.kind end

local box = Box.new(5)
box:start({ width = 2 })
box:on_hit({ kind = "stone" })
Box.found = box:Start() + box.width + #box.last

return Box
