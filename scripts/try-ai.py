#!/usr/bin/env python3
"""Tries a real AI on the mod's own prompt and tools: try-ai.py <request.json> <base url> <model> [question number ...]

request.json is a request the game sent, saved by running the self-test with MOCK_SAVE=<file>. The world is made up here, so no game is needed.
Meant for AIs on this computer. For one that needs a key, put it in the environment as AI_KEY; that can cost money.
Prints each question, the tools it used, its answer and the time, and whether it used the tool that the question calls for (and, for the blueprint, a plan that
holds up). Read the answers too: a right tool is no right answer."""
import json
import os
import sys
import time
import urllib.request

MACHINES = '''3 machines fit; the nearest 3:
Constructor m12: Iron Plate, idle (missing Iron Ingot), clock 100% (shards allow 100%), productivity 8%; uses Iron Ingot at 30/min (holds 0); makes Iron Plate at 20/min (0 waiting); draws 0.1 MW; at x 10.0, y 4.0, z 6.0, 8 m away
Constructor m13: Iron Rod, running, clock 100% (shards allow 100%), productivity 97%; uses Iron Ingot at 15/min (holds 22); makes Iron Rod at 15/min (3 waiting); draws 4 MW; at x 18.0, y 4.0, z 6.0, 14 m away
Smelter m9: Iron Ingot, paused (put on standby), clock 100% (shards allow 100%), productivity 0%; uses Iron Ore at 30/min (holds 60); makes Iron Ingot at 30/min (0 waiting); draws 0 MW; at x 2.0, y 4.0, z 6.0, 5 m away'''
WORLD = {
    'machines': MACHINES,
    'factory_overview': '3 machines, 2 of them stopped.\n- 1 x Constructor, Iron Plate: missing Iron Ingot (m12)\n- 1 x Smelter, Iron Ingot: put on standby (m9)\nPower: 1 circuits in use.\n- circuit 1: 30 of 30 MW capacity made, 8 MW used, 12 MW if everything ran at once',
    'inspect': 'The player points at Constructor m12: Iron Plate, idle (missing Iron Ingot), clock 100%, productivity 8%\n- belt in, from: Smelter m9 (Iron Ingot, paused); the slowest piece on the way takes 60/min\n- belt out, to: Storage Container m20',
    'nearby': '3 buildings within 30 m: Constructor m12, Constructor m13, Smelter m9',
    'power': '1 circuits in use.\ncircuit 1: 30 of 30 MW capacity made, 8 MW used, 12 MW if everything ran at once',
    'plan_production': 'To make 10 Reinforced Iron Plate/min, from raw materials up:\nRaw materials: 120 Iron Ore/min\n- 4 x Smelter with "Iron Ingot", each at 100% clock; 16 MW\n- 3 x Constructor with "Iron Plate", each at 100% clock; 12 MW\n- 2 x Constructor with "Iron Rod", each at 100% clock; 8 MW\n- 3 x Constructor with "Screw", each at 100% clock; 12 MW\n- 2 x Assembler with "Reinforced Iron Plate", each at 100% clock; 30 MW\nPower for these machines: 78 MW, without miners and pumps.',
    'resource_nodes': '2 nodes fit; the nearest 2.\n- Copper Ore node, normal, free; at x 210.0, y -80.0, z 12.0, 220 m east of the player\n- Copper Ore node, pure, free; at x -400.0, y 90.0, z 2.0, 410 m west of the player',
    'set_running': 'Switched on Smelter m9 (Iron Ingot).', 'set_clock': 'Set.', 'set_recipe': 'Changed.', 'ping_map': 'Put a marker on the map.',
    'recipes': '1 unlocked recipes.\n- "Iron Ingot": 1 Iron Ore (30/min) -> 1 Iron Ingot (30/min); Smelter', 'player': 'Position: x 5, y 4, z 6', 'storage': 'Stored items.\n- 400 Iron Plate: m20',
    'look': "Error: There is no screen to look at here.", 'blueprint': 'Saved the blueprint "Smelters".', 'build': 'Built.', 'set_sign': 'Changed.',
}
ASKS = [ # what is asked, and the tools that would be right
    ('Why is constructor m12 not running?', {'machines', 'inspect'}),
    ('What am I looking at?', {'inspect', 'look'}),
    ('How many machines do I need for 10 reinforced iron plates a minute?', {'plan_production', 'recipes'}),
    ('Where is the nearest copper?', {'resource_nodes'}),
    ('Turn smelter m9 back on.', {'set_running'}),
    ('Make me a blueprint with 2 smelters making iron ingots, feeding one merger.', {'blueprint'}),
]


def blueprint(plan):
    """A few of the game's own checks, for the question about two smelters and a merger: "" if it would do."""
    kinds = {p.get('id'): p.get('buildable') for p in plan.get('parts', [])}
    smelters = [i for i, kind in kinds.items() if kind == 'SmelterMk1']
    bad, taken = [], set()
    for link in plan.get('links', []):
        for end in ('from', 'to'):
            if kinds.get(link.get(end), '').startswith('Foundation'):
                bad.append('the belt "%s" to "%s": "%s" is a foundation, which has no ports' % (link['from'], link['to'], link[end]))
            port = (link.get(end), link.get(end + '_port'))
            if port[1] and port in taken:
                bad.append('port %s of "%s" already has a link' % (port[1], port[0]))
            taken.add(port)
    spots = [(p['x'], p['y'], p['id']) for p in plan.get('parts', []) if not p['buildable'].startswith('Foundation')]
    for at, (x, y, name) in enumerate(spots):
        bad += ['"%s" and "%s" are in each other\'s way' % (name, other) for u, v, other in spots[at + 1:] if abs(x - u) < 4 and abs(y - v) < 4]
    if len(smelters) != 2 or 'ConveyorAttachmentMerger' not in kinds.values() or len(plan.get('links', [])) < 2:
        bad.append('the plan has %d smelters (SmelterMk1) and %d links; the player asked for 2 smelters that feed one merger' % (len(smelters), len(plan.get('links', []))))
    return '; '.join(bad)


def ask(base, model, messages, tools):
    body = json.dumps({'model': model, 'stream': True, 'stream_options': {'include_usage': True}, 'tools': tools, 'messages': messages}).encode()
    headers = {'Content-Type': 'application/json', **({'Authorization': 'Bearer ' + os.environ['AI_KEY']} if os.environ.get('AI_KEY') else {})}
    text, calls, usage, first, start = '', [], {}, None, time.time()
    with urllib.request.urlopen(urllib.request.Request(base + '/chat/completions', body, headers), timeout=1200) as reply:
        for line in reply:
            if not line.startswith(b'data: {'):
                continue
            data = json.loads(line[6:])
            usage = data.get('usage') or usage
            for choice in data.get('choices') or []:
                delta = choice['delta']
                first = first or time.time() - start
                text += delta.get('content') or ''
                for call in delta.get('tool_calls') or []:
                    if call.get('id') and not any(c['id'] == call['id'] for c in calls):
                        calls.append({'id': call['id'], 'type': 'function', 'function': {'name': '', 'arguments': ''}})
                    calls[-1]['function']['name'] += call['function'].get('name') or ''
                    calls[-1]['function']['arguments'] += call['function'].get('arguments') or ''
    return text, calls, usage, first or 0, time.time() - start


def main():
    request, base, model, *picks = sys.argv[1:]
    saved = json.load(open(request))
    good = 0
    picks = [int(p) for p in picks] or range(len(ASKS))
    for number in picks:
        question, right = ASKS[number]
        messages, used = [saved['messages'][0], {'role': 'user', 'content': question}], []
        good_plan = False
        print('\n## %s' % question, flush=True)
        for _ in range(6):
            text, calls, usage, first, took = ask(base, model, messages, saved['tools'])
            print('  [%s in, %s out, first word %.0f s, all %.0f s]' % (usage.get('prompt_tokens'), usage.get('completion_tokens'), first, took), flush=True)
            messages.append({'role': 'assistant', 'content': text or None, **({'tool_calls': calls} if calls else {})})
            if text.strip():
                print('  ' + text.strip().replace('\n', '\n  '), flush=True)
            for call in calls:
                name = call['function']['name']
                print('  * %s(%s)' % (name, call['function']['arguments'][:1500]), flush=True)
                said = WORLD.get(name, 'Error: there is no such tool')
                try:
                    given = json.loads(call['function']['arguments'] or '{}')
                    used.append(name)
                    if name == 'blueprint':
                        wrong = blueprint(given)
                        good_plan = not wrong
                        said = 'Error: This plan can\'t be built: ' + wrong if wrong else said
                        print('    ' + (wrong or 'a good plan'))
                except ValueError:
                    print('    BAD JSON')
                messages.append({'role': 'tool', 'tool_call_id': call['id'], 'content': said})
            if not calls:
                break
        ok = bool(right & set(used)) and (good_plan or 'blueprint' not in right)
        good += ok
        print('  => %s' % ('ok' if ok else 'WRONG, wanted ' + ' or '.join(sorted(right))), flush=True)
    print('\n%s: %d of %d went right' % (model, good, len(picks)))


main()
