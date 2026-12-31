#!/usr/bin/env python3
"""A pretend AI for the checks: mock-llm.py <port>, on 127.0.0.1. Speaks Anthropic's Messages API (POST /v1/messages) and the OpenAI chat format
(POST /v1/chat/completions), always streamed and cut in odd places. It never prints a key, a header or a chat.

The first word of the player's last message picks what happens:
  hello              a plain reply, with letters of 1 to 4 bytes
  call NAME JSON     uses a tool with that input as it is, also when it isn't JSON; then says what came back
  twice NAME JSON    two calls in one reply
  forever NAME JSON  uses the tool again and again
  slow               words for 30 seconds
  busy [N] [WAIT]    429 the first N times (1), with retry-after WAIT (1), then a reply
  spent              429 as when the month's limit is reached
  refuse [late]      starts, then declines; late: and keeps the connection open for a while
  cut                runs out of tokens halfway through a tool's input
  fall               another model takes over halfway (Anthropic only)
  drop               the connection goes halfway
  fail               an error inside the reply
  denied             401, with the key in the error, as some servers do
  wrong [N]          400, the same, after N more letters
  scope              400 as for a key that is not for one workspace
  flood              uses a tool, then sends without an end
  redirect [CODE]    307, or CODE, to another host name of this machine
  big                a reply that cost a lot
  blind NAME JSON    uses a tool, then refuses its picture with a 400 (OpenAI's format only)
  count WORD         says how many messages came, whether the start of the chat was shortened, and whether the short version has that word
  seen               says how many redirected requests came, and how many had a key
Anything else is hello.

It is as strict as the real one: a request that has a wrong header or field, that changes what was said before, or that leaves a tool call without
a result, gets a 400 saying so."""
import json
import os
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SIGNATURE = r'Eq\/8B+signed\u00e9\u003d=='  # escaped in a way that no JSON writer would choose, to see that it comes back as it went
EARLIER, NOW = '[From the game, not typed by the player: what was said earlier', '[The player now says:]\n'  # VibeChats.h
WORDS = ['Caf\u00e9 ', '\u2603 snow, ', '\U0001F600 and "quotes" \\ done.\n', 'Bye.']
LOCK = threading.Lock()
TRIES, REDIRECTED = {}, {'all': 0, 'key': 0}
CHATS = {}  # by format: the start that the next request must have, the reply it must hold, and the calls it must answer


class Problem(Exception):
    pass


def need(ok, what):
    if not ok:
        raise Problem(what)


def check(kind, headers, raw, body):
    """What the real API would refuse, and what only we care about."""
    need(headers.get('Content-Type') == 'application/json', 'content-type')
    need((headers.get('Authorization') or '').startswith('Bearer ') or kind == 'other', 'no key')
    need(body.get('stream') is True, 'stream')
    messages, tools = body['messages'], body['tools']
    if kind == 'anthropic':
        need(headers.get('anthropic-version') == '2026-10-21', 'anthropic-version')
        haiku = body['model'].startswith('claude-haiku')
        need(('fallbacks' in body) != haiku and (headers.get('anthropic-beta') == 'server-side-fallback-2026-07-01') != haiku, 'fallbacks')
        need(set(body) <= {'model', 'max_tokens', 'stream', 'output_config', 'cache_control', 'fallbacks', 'system', 'tools', 'messages'}, 'an extra field')
        need(body['output_config'] == {'effort': 'medium'} and body['cache_control'] == {'type': 'ephemeral'} and body['max_tokens'] > 0, 'a setting')
        need(all(set(t) == {'name', 'description', 'input_schema', 'eager_input_streaming'} and t['input_schema']['type'] == 'object' for t in tools), 'tools')
        need(len(body['system']) == 1 and body['system'][0].pop('text').strip() and body['system'][0] == {'type': 'text', 'cache_control': {'type': 'ephemeral', 'ttl': '1h'}}, 'system')
    else:
        need(body['model'] and body['stream_options'] == {'include_usage': True}, 'a setting')
        need(all(t['type'] == 'function' and t['function']['parameters']['type'] == 'object' for t in tools), 'tools')
        need(messages[0]['role'] == 'system' and messages.pop(0)['content'].strip(), 'system')
    need(messages and messages[0]['role'] == 'user', 'the first message')
    need(all(m['content'] not in ('refuse', 'refuse late') for m in messages[:-1]), 'a refused message is still there')

    need('Player: "refuse' not in messages[0]['content'], 'a refused message is in the short version')

    # Each call has its result right behind it.
    for at, message in enumerate(messages):
        if message['role'] != 'assistant':
            continue
        after = messages[at + 1:]
        if kind == 'anthropic':
            need(message['content'] and all(b['type'] != 'text' or b['text'] for b in message['content']), 'an empty block')
            calls = [b['id'] for b in message['content'] if b['type'] == 'tool_use']
            need(all(isinstance(b['input'], dict) for b in message['content'] if b['type'] == 'tool_use'), 'an input that is no object')
            answers = [b['tool_use_id'] for b in after[0]['content'] if b['type'] == 'tool_result'] if calls and after else []
        else:
            calls = [c['id'] for c in message.get('tool_calls') or []]
            need(all(isinstance(json.loads(c['function']['arguments']), dict) for c in message.get('tool_calls') or []), 'arguments that are no object')
            answers = [m['tool_call_id'] for m in after[:len(calls)] if m['role'] == 'tool']
        need(calls == answers, 'tool calls %s have the results %s' % (calls, answers))

    chat = CHATS.get(kind)
    if EARLIER in messages[0]['content'] and not (chat and chat['first'] == messages[0]):  # another conversation from here on
        need(b'"signature"' not in raw[raw.rindex(b'"messages":'):] if kind == 'anthropic' else True, 'thoughts from before the chat was shortened')
        need(len(messages) > 1 or NOW in messages[0]['content'], 'no new message')
    elif len(messages) > 1 and chat:
        need(raw.startswith(chat['start']), 'what was said before has changed')
        rest = json.loads(b'[' + raw[len(chat['start']):].lstrip(b',').rstrip()[:-2] + b']')
        if chat['reply']:
            need(rest and rest[0] == chat['reply'], 'the last reply came back changed')
            need(kind != 'anthropic' or not chat['signed'] or SIGNATURE.encode() in raw[len(chat['start']):], 'the signature came back changed')


def typed(messages):
    """The player's last message, and how many replies there were since."""
    since = 0
    for message in reversed(messages):
        if message['role'] == 'user' and isinstance(message['content'], str):
            return message['content'].split(NOW)[-1], since
        since += message['role'] == 'assistant'
    raise Problem('no message from the player')


def results(kind, messages):
    """What the last round of tools said: [(is_error, text)]."""
    out = []
    for message in reversed(messages):
        if kind == 'other' and message['role'] == 'tool':
            out.insert(0, (message['content'].startswith('Error: '), message['content']))
        elif kind == 'anthropic' and message['role'] == 'user' and isinstance(message['content'], list):
            return [(b.get('is_error', False), b['content'][0]['text']) for b in message['content']]
        elif not (kind == 'other' and isinstance(message['content'], list)):  # that holds the pictures
            break
    return out


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *_):
        pass

    def note(self, what):
        print(time.strftime('%H:%M:%S'), what, flush=True)

    def refuse(self, status, error, headers=()):
        data = json.dumps({'type': 'error', 'error': error}).encode()
        self.send_response(status)
        for name, value in (*headers, ('Content-Type', 'application/json'), ('Content-Length', str(len(data)))):
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(data)

    def answer_json(self, value, status=200):
        data = json.dumps(value).encode()
        self.send_response(status)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def begin(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        self.send_header('Transfer-Encoding', 'chunked')
        self.end_headers()
        self.size = 0

    def put(self, data):
        while data:
            self.size = self.size % 97 + 1  # pieces of 1, 2, 3 ... 97 bytes, over and over
            piece, data = data[:self.size], data[self.size:]
            self.wfile.write(b'%x\r\n%s\r\n' % (len(piece), piece))
            self.wfile.flush()

    def event(self, data, name=None):
        text = data if isinstance(data, str) else json.dumps(data, ensure_ascii=False)
        self.put((('event: %s\n' % name if name else '') + 'data: ' + text + '\n\n').encode())

    def flood(self):
        while True:  # until the other side hangs up
            self.wfile.write(b'10000\r\n' + b': ' + b'x' * 65533 + b'\n\r\n')

    def moved(self):
        with LOCK:
            REDIRECTED['all'] += 1
            REDIRECTED['key'] += any(self.headers.get(h) for h in ('Authorization', 'x-api-key'))
        self.note('a redirected request')
        self.close_connection = True  # a GET may still name the length of a body that it doesn't bring
        self.reply('other' if self.path.endswith('completions') else 'anthropic', [('text', 'From elsewhere.')])

    def do_GET(self):  # the list of models, or what a POST becomes after a 302
        if self.path == '/v1/models':
            return self.answer_json({'object': 'list', 'data': [{'id': 'mock', 'object': 'model'}]})
        self.moved() if self.path.startswith('/moved') else self.refuse(404, {'type': 'not_found_error', 'message': 'no such address'})

    def do_POST(self):
        kind = {'/v1/messages': 'anthropic', '/v1/chat/completions': 'other'}.get(self.path)
        raw = self.rfile.read(int(self.headers.get('Content-Length') or 0))
        if self.path.startswith('/moved'):
            return self.moved()
        if self.path == '/api/create':  # Ollama's: a copy of a model with more context
            asked = json.loads(raw)
            good = asked['from'] == 'mock' and asked['parameters']['num_ctx'] > 16000 and asked['stream'] is False
            return self.answer_json({'status': 'success'} if good else {'error': 'no such model'}, 200 if good else 404)
        if not kind:
            return self.refuse(404, {'type': 'not_found_error', 'message': 'no such address'})
        try:
            body = json.loads(raw)
            with LOCK:
                check(kind, self.headers, raw, body)
            if kind == 'other' and os.environ.get('MOCK_SAVE'):  # the last request, to try a real AI with (scripts/try-ai.py)
                with open(os.environ['MOCK_SAVE'], 'wb') as file:
                    file.write(raw)
            self.play(kind, raw, body)
        except (Problem, KeyError, ValueError, TypeError, IndexError) as problem:
            self.note('%s refused: %s %s' % (kind, type(problem).__name__, problem))
            self.refuse(400, {'type': 'invalid_request_error', 'message': 'mock: %s %s' % (type(problem).__name__, problem)})
        except (BrokenPipeError, ConnectionResetError):
            self.note('the other side hung up')
            self.close_connection = True

    def play(self, kind, raw, body):
        messages = body['messages']
        text, since = typed(messages)
        what, _, rest = text.partition(' ')
        self.note('%s: %s, %d messages' % (kind, what if what.isalpha() and len(what) < 10 else '-', len(messages)))
        key = (self.headers.get('Authorization') or '').removeprefix('Bearer ')
        start = raw.rstrip()[:-2]  # without the end of the list and of the object

        def answer(parts, stop='end_turn', **more):
            self.reply(kind, parts, stop, start=start, first=messages[0], **more)

        if what == 'blind' and since and any(isinstance(m['content'], list) for m in messages):
            return self.refuse(400, {'type': 'invalid_request_error', 'message': 'this model takes no images'})
        if what in ('call', 'twice', 'forever', 'blind') and (since == 0 or what == 'forever'):
            name, _, given = rest.partition(' ')
            return answer([('think', ''), ('text', 'Let me look.')] + [('tool', name, given)] * (2 if what == 'twice' else 1), 'tool_use')
        if what in ('call', 'twice'):
            said = results(kind, messages)
            return answer([('text', 'Tools said: ' + '; '.join(('error ' if bad else 'ok ') + out for bad, out in said))])
        if what == 'slow':
            return answer([('text', 'word ')] + [('wait', .2), ('text', 'word ')] * 150)
        if what == 'busy':
            times, wait = (rest.split() + ['1', '1'][len(rest.split()):])[:2]
            with LOCK:
                TRIES[text] = TRIES.get(text, 0) + 1
                again = TRIES[text] <= int(times)
                if not again:
                    del TRIES[text]
            if again:
                return self.refuse(429, {'type': 'rate_limit_error', 'message': 'slow down'}, [('retry-after', wait)])
        if what == 'spent':
            return self.refuse(429, {'type': 'rate_limit_error', 'message': 'spent', 'details': {'error_code': 'enforced_spend_limit_reached'}}, [('retry-after', '1')])
        if what == 'denied':
            return self.refuse(401, {'type': 'authentication_error', 'message': 'Incorrect API key provided: ' + key})
        if what == 'wrong':
            return self.refuse(400, {'type': 'invalid_request_error', 'message': 'x' * int(rest or 0) + 'something is wrong with ' + key})
        if what == 'scope':
            return self.refuse(400, {'type': 'invalid_request_error', 'message': 'This API key is not scoped to a workspace, so this request must include the anthropic-workspace-id header.'})
        if what == 'flood':
            return answer([('text', 'Let me look.'), ('tool', 'ping_map', '{"word":"look"}'), ('flood',)], 'tool_use')
        if what == 'redirect':
            to = 'http://localhost:%d/moved%s' % (self.server.server_port, self.path)
            self.send_response(int(rest or 307))
            self.send_header('Location', to)
            self.send_header('Content-Length', '0')
            return self.end_headers()
        if what == 'refuse':
            return answer([('text', 'Well, first you '), ('tool', 'ping_map', '{"word":"look"}')], 'refusal', linger=3 if rest else 0)
        if what == 'cut':
            return answer([('think', ''), ('text', 'Let me build.'), ('open', 'ping_map', '{"word":"lo')], 'max_tokens')
        if what == 'fall' and kind == 'anthropic':
            return answer([('think', ''), ('text', 'First half, '), ('tool', 'ping_map', '{"word":"look"}'), ('fallback', body['model'], 'claude-opus-4-8'), ('text', 'second half.')])
        if what == 'drop':
            return answer([('think', ''), ('text', 'This will be cut'), ('drop',)])
        if what == 'fail':
            return answer([('text', 'This will fail'), ('error',)])
        if what == 'big':
            return answer([('text', 'That was dear.')], used=600000)
        if what == 'count':
            before = messages[0]['content'].partition(NOW)[0] if EARLIER in messages[0]['content'] else ''
            return answer([('think', ''), ('text', '%d messages, %s' % (len(messages), 'shortened, has it%s' % ('' if rest in before else ' not') if before else 'whole'))])
        if what == 'seen':
            return answer([('text', '%(all)d redirected, %(key)d with a key' % REDIRECTED)])
        answer([('think', '')] + [('text', word) for word in WORDS])

    def reply(self, kind, parts, stop='end_turn', used=1000, start=None, first=None, linger=0):
        """Streams parts: ('text', words), ('think', words), ('tool', name, input), ('open', name, input) which never ends, ('fallback', from, to),
        ('wait', seconds), ('drop',), ('error',), ('flood',). Keeps what the next request must have."""
        self.begin()
        blocks, whole = [], True
        send = self.anthropic if kind == 'anthropic' else self.other
        with LOCK:
            self.server.count += 1
            number = self.server.count
        if start is not None:
            with LOCK:
                before = CHATS.get(kind)
                CHATS[kind] = {'start': start, 'first': first, 'reply': None, 'signed': False}  # if it hangs up on us, we can't know how much it got
        for part in send(parts, stop, used, number, blocks):
            if part == 'gone':
                whole = False
                break
        if start is not None:
            with LOCK:
                if stop == 'refusal':  # all of that turn has to go
                    CHATS.pop(kind) if before is None else CHATS.update({kind: before})
                else:
                    kept = self.expected(kind, blocks)
                    CHATS[kind].update(reply=kept, signed=kind == 'anthropic' and bool(kept) and any(b['type'] == 'thinking' for b in kept['content']))
        time.sleep(linger)
        if whole:
            self.wfile.write(b'0\r\n\r\n')
        self.close_connection = not whole

    @staticmethod
    def expected(kind, blocks):
        if kind == 'other':
            words = ''.join(b['text'] for b in blocks if b['type'] == 'text')
            calls = [b['call'] for b in blocks if b['type'] == 'call']
            out = {'role': 'assistant', 'content': words or None}
            return {**out, 'tool_calls': calls} if calls else out if words else None
        last = max([at for at, b in enumerate(blocks) if b['type'] == 'fallback'], default=-1)
        kept = [b for at, b in enumerate(blocks) if at >= last or b['type'] in ('text', 'fallback')]
        return {'role': 'assistant', 'content': kept} if any(b['type'] in ('text', 'tool_use') for b in kept) else None

    @staticmethod
    def as_input(given):
        try:
            value = json.loads(given or '{}')
        except ValueError:
            value = None
        return value if isinstance(value, dict) else {'INVALID_JSON': given}

    def anthropic(self, parts, stop, used, number, blocks):
        on = lambda name, **data: self.event({'type': name, **data}, name)
        usage = {'input_tokens': used, 'cache_creation_input_tokens': 0, 'cache_read_input_tokens': 0, 'output_tokens': 1}
        on('message_start', message={'id': 'msg_%d' % number, 'type': 'message', 'role': 'assistant', 'model': 'claude-opus-5-6', 'content': [], 'stop_reason': None, 'usage': usage})
        on('ping')
        on('something_new', index=0)  # to be ignored
        at, previous = -1, None

        def close():
            if previous:
                on('content_block_stop', index=at)

        for part in parts:
            what = part[0]
            if what == 'wait':
                time.sleep(part[1])
                continue
            if what in ('drop', 'error'):
                if what == 'error':
                    on('error', error={'type': 'overloaded_error', 'message': 'Overloaded'})
                yield 'gone'
                return
            if not (what == 'text' and previous == 'text'):
                close()
                if what == 'flood':
                    self.flood()
                at, previous = at + 1, what
                if what == 'text':
                    blocks.append({'type': 'text', 'text': ''})
                    on('content_block_start', index=at, content_block={'type': 'text', 'text': ''})
                elif what == 'think':
                    blocks.append({'type': 'thinking', 'thinking': part[1], 'signature': json.loads('"%s"' % SIGNATURE)})
                    on('content_block_start', index=at, content_block={'type': 'thinking', 'thinking': '', 'signature': ''})
                    half = SIGNATURE.index('+')
                    for piece in (SIGNATURE[:half], SIGNATURE[half:]):
                        self.event('{"type":"content_block_delta","index":%d,"delta":{"type":"signature_delta","signature":"%s"}}' % (at, piece), 'content_block_delta')
                elif what in ('tool', 'open'):
                    call = {'type': 'tool_use', 'id': 'toolu_%d_%d' % (number, at), 'name': part[1], 'input': {}}
                    on('content_block_start', index=at, content_block=call)
                    if what == 'tool':
                        blocks.append({**call, 'input': self.as_input(part[2])})
                    for spot in range(0, len(part[2]), 5):
                        on('content_block_delta', index=at, delta={'type': 'input_json_delta', 'partial_json': part[2][spot:spot + 5]})
                elif what == 'fallback':
                    block = {'type': 'fallback', 'from': {'model': part[1]}, 'to': {'model': part[2]}}
                    blocks.append(block)
                    on('content_block_start', index=at, content_block=block)
            if what == 'text':
                blocks[-1]['text'] += part[1]
                on('content_block_delta', index=at, delta={'type': 'text_delta', 'text': part[1]})
            yield what
        if previous != 'open':
            close()
        done = {'output_tokens': 50}
        if any(part[0] == 'fallback' for part in parts):
            done['iterations'] = [{'type': 'message', 'model': 'claude-opus-5-6', 'input_tokens': used, 'output_tokens': 30},
                                  {'type': 'fallback_message', 'model': 'claude-opus-4-8', 'input_tokens': used, 'output_tokens': 50}]
        on('message_delta', delta={'stop_reason': stop, 'stop_sequence': None}, usage=done)
        on('message_stop')

    def other(self, parts, stop, used, number, blocks):
        on = lambda delta, reason=None: self.event({'id': 'c%d' % number, 'object': 'chat.completion.chunk', 'choices': [{'index': 0, 'delta': delta, 'finish_reason': reason}]})
        on({'role': 'assistant', 'content': ''})
        calls = 0
        for part in parts:
            what = part[0]
            if what == 'wait':
                time.sleep(part[1])
            elif what in ('drop', 'error'):
                if what == 'error':
                    self.event({'error': {'type': 'overloaded_error', 'message': 'Overloaded'}})
                yield 'gone'
                return
            elif what == 'flood':
                self.flood()
            elif what == 'text':
                blocks.append({'type': 'text', 'text': part[1]})
                on({'content': part[1]})
            elif what in ('tool', 'open'):
                name, given = part[1], part[2]
                one = {'id': 'call_%d_%d' % (number, calls), 'type': 'function', 'function': {'name': name, 'arguments': ''}}
                on({'tool_calls': [{'index': calls, **one}]})
                for spot in range(0, len(given), 5):
                    on({'tool_calls': [{'index': calls, 'function': {'arguments': given[spot:spot + 5]}}]})
                calls += 1
                if what == 'tool':
                    good = self.as_input(given)
                    whole = (given or '{}') if 'INVALID_JSON' not in good else '{"INVALID_JSON":%s}' % json.dumps(given, ensure_ascii=False)
                    blocks.append({'type': 'call', 'call': {**one, 'function': {'name': name, 'arguments': whole}}})
            yield what
        on({}, {'end_turn': 'stop', 'tool_use': 'tool_calls', 'refusal': 'content_filter', 'max_tokens': 'length'}[stop])
        self.event({'choices': [], 'usage': {'prompt_tokens': used, 'completion_tokens': 50, 'total_tokens': used + 50}})
        self.event('[DONE]')


if __name__ == '__main__':
    if len(sys.argv) != 2 or not sys.argv[1].isdigit():
        sys.exit('usage: mock-llm.py <port>')
    server = ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Handler)
    server.daemon_threads = True
    server.count = 0
    print('mock-llm on http://127.0.0.1:%s' % sys.argv[1], flush=True)
    server.serve_forever()
