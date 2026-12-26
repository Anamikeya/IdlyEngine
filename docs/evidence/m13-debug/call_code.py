# Milestone 13, slice 3b: is the machine code of a script's call the one it was? Compiles an earlier commit's
# script_runtime.cpp with the build's own command, disassembles it and the build's, and compares function by function, with
# addresses, jump targets and the names of unnamed things taken out.
#   python -I docs/evidence/m13-debug/call_code.py <commit> <scratch folder>       from the repository's root, after a build
import collections, io, os, re, subprocess, sys, tarfile

commit, scratch = sys.argv[1], os.path.abspath(sys.argv[2])
build, name = "build-m8-windows-msvc-release", "script_runtime.cpp"
root, old = os.getcwd(), os.path.join(scratch, "earlier")
os.makedirs(old, exist_ok=True)

def msvc(command):
	batch = os.path.join(scratch, "run.cmd") # msvc.cmd's own rules for quotes do not matter then.
	with open(batch, "w", newline="\r\n") as file: file.write("@echo off\n" + command + "\n")
	return subprocess.run(f'cmd /c "tools\\msvc.cmd {batch}"', check=True, capture_output=True, text=True, errors="replace").stdout

parts = ["Engine/Scripting", "cmake/thirdparty/lua_budget"]
with tarfile.open(fileobj=io.BytesIO(subprocess.run(["git", "archive", commit, *parts], check=True, capture_output=True).stdout)) as archive:
	archive.extractall(old, filter="data")
commands = msvc(f"ninja -C {build} -t commands engine_scripting").splitlines()
compile = next(line for line in commands if name in line and "cl.exe" in line)
for part in parts:
	compile = compile.replace(os.path.join(root, *part.split("/")), os.path.join(old, *part.split("/")))
target = re.search(r"/Fo(\S+)", compile)[1]
earlier = os.path.join(scratch, "earlier.obj")
compile = compile.replace("/Fo" + target, "/Fo" + earlier).replace("/showIncludes", "").replace("/FS", "")
compile = re.sub(r"/Fd\S+", lambda _: "/Fd" + os.path.join(scratch, "earlier.pdb"), compile)
msvc(f"cd /d {os.path.join(root, build)}\n{compile}")

# dumpbin gives this kind of file's code without names, one section after another: the names come from its list of symbols.
def functions(path):
	unnamed = lambda text: re.sub(r"\?A0x\w+|<lambda_\w+>", "A", text)
	names, code_sections = {}, set()
	for line in msvc(f"dumpbin /symbols {path}").splitlines():
		found = re.match(r"\w+ (\w{8}) SECT(\w+)\s+notype( \(\))?\s+\w+\s+\| (\S+)", line)
		if not found: continue
		section = int(found[2], 16)
		if found[4].startswith(".text"): code_sections.add(section)
		elif found[3] and int(found[1], 16) == 0: names.setdefault(section, unnamed(found[4]))
	blocks = []
	for line in msvc(f"dumpbin /disasm:nobytes {path}").splitlines():
		found = re.match(r"  ([0-9A-F]{16}): (.*)", line)
		if not found: continue
		if int(found[1], 16) == 0: blocks.append([])
		text = re.sub(r"^(j\w+\s+).*$", r"\1L", found[2].strip())
		blocks[-1].append(unnamed(re.sub(r"\$\w+|\b[0-9A-F]{16}h?\b", "L", text)))
	assert len(blocks) == len(code_sections), (len(blocks), len(code_sections))
	out = collections.defaultdict(list)
	for section, code in zip(sorted(code_sections), blocks): out[names.get(section, "(no name)")].append(tuple(code))
	return {label: sorted(bodies) for label, bodies in out.items()}

before, after = functions(earlier), functions(os.path.join(build, target))
same = [label for label in before if before[label] == after.get(label)]
print(f"{name}: {commit} against the build. {len(before)} functions before, {len(after)} after, {len(same)} of one name with the same instructions")
for label in sorted(set(before) | set(after)):
	if label in same: continue
	count = lambda where: "none" if label not in where else str(sum(map(len, where[label])))
	print(f"  differs: {label[:150]}: {count(before)} instructions before, {count(after)} after")
for wanted in ("?call@Impl@ScriptRuntime", "?protected_call@Impl@ScriptRuntime"):
	for label in sorted(set(before) | set(after)):
		if label.startswith(wanted): print(f"  {'the same' if label in same else 'NOT THE SAME'}: {label[:150]}")
