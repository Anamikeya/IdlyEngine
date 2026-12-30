-- Whoever has read the folder may open the chest's drawer. What a drawer or a folder does of itself is in Assets/objects;
-- a script is for what one thing has to do with another.
local Folder = { properties = { chest = Entity() } }

function Folder:on_interact(action, phase, actor)
  if action ~= "read" or phase ~= "end" then return end
  if self.chest:object_state("lock") == "locked" then
    self.chest:set_object_state("lock", "unlocked")
    engine.game.announce("Something clicks in the chest")
  end
end

return Folder
