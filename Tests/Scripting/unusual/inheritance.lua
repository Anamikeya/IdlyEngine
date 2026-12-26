-- Classes by metatable: a base the script builds on, whose fields and functions the script itself never sets.
local Base = {}
Base.__index = Base
Base.speed = 2
function Base:describe() return self.name .. " at " .. self.speed end
function Base.new(name) return setmetatable({ name = name, tags = {} }, Base) end
function Base:tag(tag)
  self.tags[#self.tags + 1] = tag
  return self
end

local Animal = setmetatable({}, { __index = Base, __call = function(class, name) return setmetatable(Base.new(name), class) end })
Animal.__index = Animal
Animal.__tostring = function(animal) return "<" .. animal.name .. ">" end
Animal.__eq = function(a, b) return a.name == b.name end
Animal.__len = function() return 4 end
Animal.__add = function(a, b) return Animal(a.name .. b.name) end
Animal.__mul = function(a, b) return type(a) == "number" and Animal(b.name:rep(a)) or a end
function Animal:sound() return self.noise or "..." end

local Pet = setmetatable({ properties = { home = Vec3(0, 0, 0) } }, { __index = Base })

function Pet:start()
  self.name = "Pet"
  self.tags = {}
  self:tag("tame"):tag("small")
  self.text = self:describe()
  local cat, dog = Animal("cat"), Animal("dog")
  self.both = tostring(cat + dog) .. #cat .. tostring(cat == dog) .. (2 * cat).name .. (cat * 1).name
  self.sound = cat:sound()
  self.speed = self.speed + 1
end

return Pet
