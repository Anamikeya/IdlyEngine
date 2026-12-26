-- The engine's values in every way they can be written.
local Values = { properties = { offset = Vec3(1, 2, 3), tint = Color(1, 0.5, 0), sound = Asset(), who = Entity(), by = 1.5 } }

local half <const> = 0.5
local V, find = Vec3, engine.find
local input, camera = engine.input, engine.camera

function Values:start()
  local a, b = self.offset, V(1, 1, 1)
  self.sum = (2 * a + b * half - a / 2 - -b):length() + (a * self.by):dot(b) + a:cross(b).x
  self.dot = Vec3.dot(a, b) + a.dot(a, b) + Vec3.length(a)
  self.turned = (Quat.from_euler(0, 90, 0) * Quat.axis_angle(V(0, 1, 0), 45)):inverse():rotate(a):normalized().y
  self.angles = self.entity.world_rotation:euler().y
  self.alpha = self.tint.a + Color().r + Color(1, 1, 1, 0.5).a
  self.none = self.sound.name == "" and Asset("").name == "" and not self.who.valid
  self.same = self.who == Entity() and self.entity ~= nil and self.entity.id > 0
  self.entity.velocity = self.entity.velocity or V()
  self.entity.position, self.entity.rotation = a, Quat()
  self.entity.scale = b * 2
  self.entity:play("Walk")
  self.entity:play("Walk", nil, false)
  self.entity:play("Walk", self.sum > 5 and 0.5 or 1)
  self.entity:fire_effect()
  self.entity:fire_effect(nil, V(0, 1, 0))
  self.entity:fire_effect(self.who.valid and self.who.position or nil)
  self.entity:set_param("speed", 1)
  self.entity:set_param("grounded", self.sum > 1)
  engine.spawn(self.entity, nil, Quat())
  engine.spawn(self.entity, false)
  engine.raycast(a, V(0, -1, 0), nil, self.entity)
  Entity.damage(self.entity, 5)
  local ok = pcall(self.entity.damage, self.entity, 5) and pcall(engine.game.win)
  self.ok = ok and select(2, pcall(find, "Other")) ~= nil
  self.held = input.held("Jump") or input["pressed"]("Fire") or input.axis("move_x") > 0
  camera.set_target(self.entity)
  camera.turn(camera.yaw() / 2, -camera.pitch())
  for index, child in ipairs(self.entity:children()) do self.child = child.name .. index end
  for _, target in pairs(engine.game.targets()) do target:damage(1) end
  self.count = #engine.game.targets() + #self.entity:children()[1].name
  engine.game.announce("score " .. engine.game.score() .. " of " .. tostring(self.by))
  engine.game.add_score(engine.game.targets_left() * 10, "Left: " .. engine.ticks())
  if engine.game.phase() == "playing" then log.warn(self.entity, a, self.tint, engine.time()) end
  print()
  engine.horde.set_spawning(self.entity, not self.ok)
end

return Values
