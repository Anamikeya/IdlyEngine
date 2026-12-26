-- Properties given after the class is made, fields that are nil at first, and questions asked through another name.
local Late = {}
Late.properties = { speed = 3, rate = 1.5, target = Entity() }
Late.__index = Late

local sound = engine.sound
local louder
louder = engine.louder
local weather = WEATHER
local storm = weather
if sound then engine.sound.play("start") end
if louder ~= nil then engine.louder(2) end
if storm then WEATHER.stop() end

function Late:start()
  self.goal = false
  self.music = engine.music
  if self.music then engine.music.play("theme") end
  self.total = self.speed + self.rate
end

function Late:tick()
  -- Another script may set these two.
  if self.goal then self.goal = self.goal.position end
  local door = self.door or "none"
  if door == "none" then self.text = door:upper() end
  -- At the first tick there is no guest yet.
  local who = self.guest or "nobody"
  if who == "nobody" then self.name = who:upper() end
  local label = self.guest and "guest" or { width = 2 }
  if type(label) ~= "string" then self.width = label.width end
  self.guest = self.entity
  self.door = nil
end

return Late
