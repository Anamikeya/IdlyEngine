-- A class written straight into its return, functions as fields.
return {
  properties = { speed = 1 },
  start = function(self)
    self.at = self.entity.position
    self.elapsed = 0
  end,
  tick = function(self, dt)
    self.elapsed = self.elapsed + dt * self.speed
    self.entity.position = self.at + Vec3(0, math.sin(self.elapsed), 0)
  end,
}
