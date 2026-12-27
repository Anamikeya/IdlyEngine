-- Names that may not be there, asked for before they are used: an older engine, an option another script sets.
local Careful = { properties = { target = Entity(), loud = false } }

if engine.sound then engine.sound.play("start") end
if engine.input.vibrate ~= nil then engine.input.vibrate(1) end
local music = engine.music
if music then music.play("theme") end
local weather = engine.weather or { now = function() return "clear" end }
local options = OPTIONS or { volume = 1 }
local debugging = DEBUG and DEBUG.level
local no_files = io == nil and os == nil and type(debug) == "nil"
if SETTINGS then options.volume = SETTINGS.volume end
if type(engine.record) == "function" then engine.record() end
if type(profile) == "function" then profile("start") end
local spawn_many = engine.spawn_many or function(entity, n)
  for _ = 1, n do engine.spawn(entity) end
end

function Careful:start()
  self.weather = weather.now()
  self.volume = options.volume
  self.quiet = no_files and not debugging
  spawn_many(self.entity, 2)
  local target = self.target.valid and self.target.script
  if target and target.press then target:press(self.entity) end
  if self.entity.set_material then self.entity:set_material("red") end
  local other = engine.find("Other")
  self.other = other and other.script and other.script.opened or false
  if self.hidden_by_other then self.quiet = true end
  self.level = self.level or 1
  self.chosen = self.pick and self.pick() or "none"
  if self.entity.velocity == nil or not self.entity.parent then return end
  self.speed = self.entity.velocity:length()
end

return Careful
