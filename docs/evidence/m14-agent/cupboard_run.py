"""The second pass of the recorded run: a cupboard made, fitted, used and tested over MCP, in a new Third Person project.

python -I docs/evidence/m14-agent/cupboard_run.py <bin folder> <scratch folder>

Starts engine_editor.exe hidden with a discovery folder and settings of its own, talks to it through engine_mcp.exe as an
assistant's client does, and writes transcript.txt and the pictures into the scratch folder. Stops the editor it started.
"""
import base64, json, os, re, shutil, subprocess, sys, time

bins, work = (os.path.abspath(p) for p in sys.argv[1:3])
repo = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
project, found = os.path.join(work, 'project'), os.path.join(work, 'mcp')
if os.path.exists(work):
    sys.exit('the scratch folder is there already: ' + work)
shutil.copytree(os.path.join(repo, 'Templates', 'ThirdPerson', 'Project'), project)
os.makedirs(found)
hidden = subprocess.STARTUPINFO(dwFlags=subprocess.STARTF_USESHOWWINDOW, wShowWindow=0)
editor = subprocess.Popen([os.path.join(bins, 'engine_editor.exe'), '--hidden', '--mcp', '--mcp-dir', found, '--config-dir', os.path.join(work, 'config'), '--project', project],
                          cwd=bins, startupinfo=hidden, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
log = open(os.path.join(work, 'transcript.txt'), 'w', encoding='utf-8', newline='\n')
pictures, calls, wrong = 0, 0, []
try:
    while not os.listdir(found):
        time.sleep(0.2)
        if editor.poll() is not None:
            sys.exit('the editor ended')
    time.sleep(1.5)
    relay = subprocess.Popen([os.path.join(bins, 'engine_mcp.exe'), '--project', project, '--discovery-dir', found], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding='utf-8')

    def rpc(method, params, id=None):
        message = {'jsonrpc': '2.0', 'method': method, 'params': params}
        if id:
            message['id'] = id
        relay.stdin.write(json.dumps(message) + '\n')
        relay.stdin.flush()
        return json.loads(relay.stdout.readline()) if id else None

    rpc('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {}, 'clientInfo': {'name': 'cupboard-run', 'version': '1'}}, 1)
    rpc('notifications/initialized', {})

    def call(tool, **arguments):
        global pictures, calls
        calls += 1
        start = time.perf_counter()
        result = rpc('tools/call', {'name': tool, 'arguments': arguments}, calls + 1)['result']
        ms = (time.perf_counter() - start) * 1000
        text = ''
        for part in result['content']:
            if part['type'] == 'image':
                pictures += 1
                name = f'{pictures:02}-{tool}.png'
                open(os.path.join(work, name), 'wb').write(base64.b64decode(part['data']))
                log.write(f'[picture {name}]\n')
            else:
                text += part['text']
        log.write(f'{tool} {json.dumps(arguments, ensure_ascii=False)}\n    ({ms:.0f} ms) {"ERROR " if result.get("isError") else ""}{text}\n\n')
        if result.get('isError'):
            wrong.append(tool + ': ' + text)
        return json.loads(text) if text.startswith('{') else text

    def want(what, holds):
        print(('ok    ' if holds else 'WRONG ') + what)
        if not holds:
            wrong.append(what)

    call('guide', about='make a cupboard with a door that the character opens')
    call('guide', about='fitting')
    guide = call('guide', about='reaching')

    # The character first: the guide's own file for the Mannequin.
    hero = re.search(r'```text Assets/objects/hero\.object\n(.*?)```', guide, re.S).group(1)
    want('the clips of the character file are in the model', call('script_check', asset='objects/hero.object', text=hero, model='models/Mannequin.glb')['missing_clips'] == [])
    call('script_write', asset='objects/hero.object', text=hero)
    call('asset_assign', entity=8, asset='objects/hero.object')

    cupboard = '''ENGINE_OBJECT 1
name "Cupboard"
state door closed open
part door "Door"
pose door door closed at 0 0 0
pose door door open at 0 0 0 rot 0 -90 0 time 0.9
point front at 0.36 0 0.75 yaw 180           # beside the door's swing
point side at 0.10 0 0.85 yaw 180            # nearer to the open door
point handle on door at 0.53 1.05 0.05
point edge on door at 0.59 1.05 0            # what one takes hold of to shut it
point focus at 0 1.0 0
action open "Open the cupboard"
  when door closed
  stand front
  enter reach
  hand right handle from 0 to 0.5            # lets go before the door has turned past the arm
  set door open at touch
action close "Close the cupboard"
  when door open
  stand side
  enter reach
  hand any edge from 0 to 0.9
  set door closed at touch
'''
    call('script_write', asset='objects/cupboard.object', text=cupboard)
    placed = call('entity_create', name='Cupboard', object='objects/cupboard.object', position=[-3, 0, -3])
    body, door = placed['id'], placed['parts'][0]['id']
    box = 'COMPONENT Collider\nshape choice 1\n'
    call('entity_set', id=door, component='COMPONENT Transform\nposition vector -0.3 0 0\nCOMPONENT Rigid Body\nkind choice 1\nCOMPONENT Collider\nshape choice 1\ncenter vector 0.3 0.78 0.01\nhalf_extents vector 0.295 0.74 0.01\n')
    for name, parent, at, size, color, solid in [
            ('Door Panel', door, [0.3, 0.78, 0.01], '0.59 1.48 0.02', '0.25 0.4 0.42', False),
            ('Door Handle', door, [0.53, 1.05, 0.04], '0.02 0.16 0.04', '0.8 0.8 0.8', False),
            ('Side Left', body, [-0.29, 0.775, -0.225], '0.02 1.55 0.45', '0.2 0.33 0.35', True),
            ('Side Right', body, [0.29, 0.775, -0.225], '0.02 1.55 0.45', '0.2 0.33 0.35', True),
            ('Back', body, [0, 0.775, -0.44], '0.56 1.55 0.02', '0.2 0.33 0.35', True),
            ('Bottom', body, [0, 0.02, -0.225], '0.56 0.04 0.43', '0.2 0.33 0.35', True),
            ('Top', body, [0, 1.54, -0.225], '0.56 0.02 0.43', '0.2 0.33 0.35', True),
            ('Shelf', body, [0, 0.8, -0.225], '0.56 0.02 0.41', '0.5 0.35 0.2', True)]:
        call('entity_create', name=name, parent=parent, position=at, mesh='cube',
             components=[f'COMPONENT Transform\nscale vector {size}\n', f'COMPONENT Mesh Renderer\ncolor vector {color}\n'] + ([box] if solid else []))

    for action in ('open', 'close'):
        seen = call('interaction_preview', object='cupboard', action=action)
        print(action, json.dumps(seen['now']['hands_on_grips']), 'to mend:', seen['to_mend'])
        want(f'nothing to mend in {action}', seen['to_mend'] == [])
        call('interaction_preview', object='cupboard', action=action, tick=40, view='back')

    # A script on it, stopped at a breakpoint in the middle of the use.
    call('script_write', asset='Scripts/Cupboard.lua', text='local Cupboard = { properties = { opened = 0 } }\n\nfunction Cupboard:on_interact(action, phase, actor)\n  if action == "open" and phase == "end" then self.opened = self.opened + 1 end\nend\n\nreturn Cupboard\n')
    call('asset_assign', entity=body, asset='Scripts/Cupboard.lua')
    call('debug_breakpoints', script='Scripts/Cupboard.lua', breakpoints=[{'line': 4, 'condition': 'phase == "end"'}])
    call('play')
    call('pause')
    used = call('interaction_use', object='cupboard', action='open')
    want('the use stops at Cupboard:4 (' + used['outcome'] + ')', used.get('stopped_at') == 'Cupboard:4')
    call('debug_variables')
    call('debug_breakpoints', script='Scripts/Cupboard.lua', breakpoints=[])
    call('debug_continue', how='continue')
    call('step', ticks=5)
    here = call('interactions_list', object='cupboard')['objects'][0]
    want('it is open after debug_continue', here['states']['door'] == 'open')
    want('nothing is wrong with it', here['problems'] == [])
    call('play')
    call('viewport_capture', width=640, ui=True)
    call('pause')
    used = call('interaction_use', object='cupboard', action='close')
    want('it is shut again (' + used['outcome'] + ')', used['outcome'] == 'done')
    call('stop')

    call('script_write', asset='Tests/cupboard.test', text='''test "The cupboard is opened and shut again"
tick 5: use "cupboard" open
tick 5: expect object "cupboard" door is open within 400 ticks
tick 400: expect "Cupboard" script opened is 1
tick 400: use "cupboard" close
tick 400: expect object "cupboard" door is closed within 400 ticks
tick 800: expect actor action is none
tick 800: expect log has no "Interactions:"
''')
    call('scene_save')
    tests = call('tests_run', only=['Tests/cupboard.test'])
    want(f"its test passes ({tests['passed']} passed, {tests['failed']} failed)", tests['passed'] == 1 and tests['failed'] == 0 and tests['errors'] == 0)
    relay.stdin.close()
    relay.wait()
finally:
    log.close()
    editor.terminate()
print(f'{calls} calls, {pictures} pictures, {len(wrong)} wrong')
sys.exit(bool(wrong))
