"""Breaks the parser one part at a time and sees which test fails for it. Works on copies in a scratch folder: the
repository is only read. The working build must be up to date (it lends its test object and libraries).

    tools\\msvc.cmd python -I docs\\evidence\\m13-check\\mutations.py <scratch folder>
"""
import ctypes, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# Some of these end in a crash: no dialog for it, here or in what is started from here.
ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)

repo = Path(__file__).resolve().parents[3]
build = repo / "build-m8-windows-msvc-release"
source = (repo / "Engine/Scripting/src/lua_syntax.cpp").read_text(encoding="utf-8")

# name, text to replace (must occur once), replacement
parts = [
    ("words[] order", '"end", "false"', '"false", "end"'),
    ("\\r\\n is one line", "if (is_newline(peek()) && peek() != first) ++at_;", ""),
    ("number then letter", "if (is_letter(peek())) ++at_;\n\t\tconst std::string_view text", "const std::string_view text"),
    ("exponent sign", "if (peek() == '+' || peek() == '-') ++at_;", ""),
    ("hexadecimal exponent", "hex ? 'p' : 'e'", "'e'"),
    ("integer too large is a float", "if (value > (largest - add) / 10) return false;", ""),
    ("largest integer", "(largest - add) / 10", "(largest - add - 1) / 10"),
    ("decimal escape's limit", "if (value > 255)", "if (value > 256)"),
    ("\\z passes line ends", "if (is_newline(peek())) newline();\n\t\t\t\telse ++at_;", "++at_;"),
    ("\\u's limit", "0x7FFFFFFFu >> 4", "0x7FFFFFFFu >> 3"),
    ("UTF-8's first byte", "while (value > fits);", "while (value > 2 * fits);"),
    ("first line end of a long string", "if (is_newline(peek())) newline(); // A line's end", "// A line's end"),
    ("\\r\\n in a long string is \\n", "newline();\n\t\t\t\tif (keep) put('\\n');", "if (keep) put(peek());\n\t\t\t\tnewline();"),
    ("closing bracket's level", "if (closing == level) {", "if (closing != not_a_bracket) {"),
    ("]=] inside ]==]", "} while (peek() == '=');", "} while (peek() == '=' || peek() == ']');"),
    ("[= without a second [", "if (peek(1) == '=') not_understood", "if (false) not_understood"),
    ("a zero byte ends the text", "return i < text_.size() ?", "return i < text_.size() && text_[i] != 0 ?"),
    ("the locale's decimal point", "number.replace(point, 1, std::localeconv()->decimal_point);", "{}"),
    ("bytes in a message", "if (c >= ' ' && c <= '~') found += c;", "if (true) found += c;"),
    ("comment's text", "made.text.begin = at_;", "made.text.begin = at_ - 1;"),
    ("^ binds to the right", "return {14, 13};", "return {14, 14};"),
    (".. binds to the right", "return {9, 8};", "return {9, 9};"),
    ("| before ~", "case Operator::BitOr: return {4, 4};", "case Operator::BitOr: return {5, 5};"),
    ("unary binds under ^", "unary_precedence = 12", "unary_precedence = 14"),
    ("return ends its block", "== StmtKind::Return) break;", "== StmtKind::Return) continue;"),
    ("return's ;", "made.values = expressions();\n\t\t\ttake(';');", "made.values = expressions();"),
    ("only calls stand alone", "if (kind != ExprKind::Call && kind != ExprKind::MethodCall)", "if (false)"),
    ("what can be assigned to", "expr.kind != ExprKind::Name && expr.kind != ExprKind::Field && expr.kind != ExprKind::Index", "false"),
    ("a method's arguments", 'if (!at_arguments()) unexpected("a method\'s arguments");', ""),
    ("name = in a table", "ahead().kind == Tok::Symbol && ahead().symbol == '='", "ahead().kind == Tok::Symbol && ahead().symbol != '}'"),
    ("; in a table", "if (!take(',') && !take(';')) break;", "if (!take(',')) break;"),
    ("... comes last", "while (!made.vararg && take(','));", "while (take(','));"),
    ("method flag", "made.method = method;", ""),
    ("unknown attribute", 'else not_understood(attribute.begin, "unknown attribute");', ""),
    ("text after the last block", 'if (!is(Tok::EndOfText)) unexpected("the end of the script");', ""),
    ("the nesting limit", "if (parser.nesting_ >= parser.limits_.nesting)", "if (false)"),
    ("a lower nesting limit", "parser.nesting_ >= parser.limits_.nesting", "parser.nesting_ >= parser.limits_.nesting - 20"),
    ("the height limit", "if (height >= limits_.height)", "if (false)"),
    ("height of a table's fields", "cover(height, field.value);", ""),
    ("the size limit", "source.size() > held.bytes", "source.size() > held.bytes + 1"),
    ("span's end", "made.span = {begin, last_end_};\n\t\tint height = 0;\n\t\tcover(height, made.left);",
     "made.span = {begin, token_.span.end};\n\t\tint height = 0;\n\t\tcover(height, made.left);"),
    ("operator's place", "made.token = sign;\n\t\tmade.left = left;", "made.token = {sign.begin, sign.begin + 1};\n\t\tmade.left = left;"),
    ("columns from 1", "static_cast<int>(offset - start) + 1", "static_cast<int>(offset - start)"),
]

commands = subprocess.run(["ninja", "-C", str(build), "-t", "commands", "script_check_tests"], capture_output=True, text=True, check=True).stdout.splitlines()
compile_line = next(c for c in commands if "lua_syntax.cpp.obj" in c and "cl.exe" in c.lower() and " -c " in c)
compile_line = re.search(r"\S*cl\.exe.*", compile_line, re.I).group(0)
libs = [build / "lib/engine_test_framework.lib", build / "lib/gameengine_lua.lib"]
libs = [next(build.rglob(p.name)) for p in libs]
test_object = next(build.rglob("script_check_tests.cpp.obj"))


def run(job):
    number, (name, old, new) = job
    if source.count(old) != 1:
        return name, f"THE TEXT TO REPLACE OCCURS {source.count(old)} TIMES"
    folder = Path(sys.argv[1]) / f"m{number}"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "lua_syntax.cpp").write_text(source.replace(old, new), encoding="utf-8")
    line = re.sub(r"/Fo\S+", "/Folua_syntax.obj", compile_line)
    line = re.sub(r"/Fd\S+", "/Fdx.pdb", line)
    line = re.sub(r"\S+lua_syntax\.cpp$", "lua_syntax.cpp", line.strip())
    made = subprocess.run(line, cwd=folder, capture_output=True, text=True)
    if made.returncode:
        return name, "DOES NOT COMPILE: " + made.stdout[-300:]
    made = subprocess.run(["link", "/nologo", "/OUT:t.exe", "lua_syntax.obj", str(test_object), *map(str, libs)], cwd=folder, capture_output=True, text=True)
    if made.returncode:
        return name, "DOES NOT LINK: " + made.stdout[-300:]
    try:
        out = subprocess.run([str(folder / "t.exe")], cwd=folder, capture_output=True, text=True, errors="replace", timeout=60)
    except subprocess.TimeoutExpired:
        return name, "hangs (killed after 60 s)"
    failed = re.findall(r"\[FAIL\] (\w+)", out.stdout + out.stderr)
    if failed:
        return name, "fails: " + ", ".join(failed)
    return name, "ends with an error" if out.returncode else "NOT NOTICED"


jobs = list(enumerate(parts))
with ThreadPoolExecutor(6) as pool:
    results = list(pool.map(run, jobs))
for name, result in results:
    print(f"{name:36} {result}")
print(f"{sum(r.startswith(('fails', 'hangs', 'ends')) for _, r in results)} of {len(results)} noticed")
