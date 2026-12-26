local S = { properties = { a = Vec3(0, 0, 0), b = Vec3(0, 0, 0), speed = 2 } }
function S:tick(dt)
	local t = self.t or {x = 0, y = 0, z = 0}
	self.t = t
	local key = "z"
	for i = 1, 5000 do t.x = i t.y = i t[key] = i end
end
return S
