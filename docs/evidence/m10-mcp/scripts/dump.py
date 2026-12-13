import json, sys
sys.path.insert(0, sys.argv[4])
from mcpc import Client
c = Client(sys.argv[1], sys.argv[2])
ok, ents, _ = c.call("scene_entities", {})
dump = []
for e in ents["entities"]:
    ok, g, _ = c.call("entity_get", {"id": e["id"]})
    dump.append(g)
json.dump(dump, open(sys.argv[3], "w"), indent=1, sort_keys=True)
print(len(dump))
c.close()
