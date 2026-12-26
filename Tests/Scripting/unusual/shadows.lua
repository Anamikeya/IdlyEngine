-- Names that shadow the engine's and Lua's, as locals, parameters, loop variables and globals of the script.
local real = engine
local engine = { gmae = { win = function() return "mine" end }, find = function(a, b, c) return { postion = a + b + c } end }
local log = { info = 5, warnings = {} }
local Shadow = {}

function log.debug(text) log.warnings[#log.warnings + 1] = text end
local function print(a, b) return a, b end
local function measure(Vec3) return Vec3.width * Vec3.height end
local function pick(math, string) return math.clamp and string.trim end

helper_calls = 0
function helper() helper_calls = helper_calls + 1 end
tostring = function(value) return "<" .. type(value) .. ">" end
shared = { inner = {} }
function shared.inner.run(n) return n end

function Shadow:start()
  self.won = engine.gmae.win()
  self.sum = engine.find(1, 2, 3).postion
  log.debug("text")
  self.logged = #log.warnings + log.info
  self.printed = print(1, 2)
  self.area = measure({ width = 2, height = 3 })
  self.picked = pick({ clamp = 1 }, { trim = 2 })
  for _, Entity in ipairs({ { nmae = "a" }, { nmae = "b" } }) do self.last = Entity.nmae end
  for math = 1, 2 do self.math = math end
  helper()
  self.calls = helper_calls + shared.inner.run(1)
  self.text = tostring(5)
  local type = "a name"
  self.type = type
  do
    local real = { gmae = 1 }
    self.gmae = real.gmae
  end
  self.ticks = real.ticks()
  local self = { postion = 1, entity = { nmae = 2 } }
  helper_calls = self.postion + self.entity.nmae
end

return Shadow
