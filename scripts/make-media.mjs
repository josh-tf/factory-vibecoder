// The README's and wiki's pictures (docs/media): banner, logo, the two things you build, and the windows as VibeWidget.cpp lays them out.
// First the renders:  blender -b --factory-startup --python scripts/make-models.py -- docs/media media
// Then:               node scripts/make-media.mjs   (see brand.mjs for what it needs; MONO: the engine's DroidSansMono.ttf)
// The chats are made up, but every tool, question and button is the game's own wording.
import {readFileSync} from 'node:fs';
import {banner, draw, lineup, logo} from './brand.mjs';
const MONO = process.env.MONO ?? new URL('../../.toolchains/UnrealEngineCSS/Engine/Content/Slate/Fonts/DroidSansMono.ttf', import.meta.url).pathname;
const render = n => `docs/media/render-${n}.png`, ink = '#7A3208';
const css = `@font-face{font-family:M;src:url(data:font/ttf;base64,${readFileSync(MONO).toString('base64')})}
.w{width:1120px;background:#D9CFB8;padding:0 12px 12px;font:18.7px/1.25 M;color:#A6EDB8}
.h{height:50px;display:flex;align-items:center;gap:8px;color:#2B2A26;font-size:17.3px;white-space:nowrap}.h i{width:14px;height:14px;background:#E8752A;margin:0 6px 0 4px}.h em{font-style:normal;color:#5E5747;font-size:16px;flex:1;padding:0 10px}
.h b{font-weight:400;background:#BDB197;padding:8px 14px}
.s{background:#07110B}.t{padding:20px 20px 16px;white-space:pre-wrap;display:flex;flex-direction:column;gap:12px}
.u{color:#FFC46B}.x{color:#6DB386}.i{color:#E4FFEA}.c{color:#8FD8F0}.r{color:#FF8A73}
.d{background:#1C3A27;color:#E4FFEA;padding:8px 14px;font-size:17.3px;white-space:nowrap}.d.go{background:#2F7A48}.d.z{background:#9C3826}
.k{padding:0 20px 14px;display:flex;align-items:center;gap:12px}.in{background:#0E1D13;flex:1;padding:10px 14px;color:#53735e;min-height:66px}
.f{font-size:16px;padding:10px 20px;border-top:2px solid #1E4A2E}
.a{background:#15251A;border-left:6px solid #FFC46B;margin:0 20px 14px;padding:12px 16px;white-space:pre-wrap;color:#E4FFEA}.row{display:flex;flex-wrap:wrap;gap:10px;align-items:center;white-space:normal}
.l{color:#6DB386;font-size:16px;margin:16px 0 8px}.n{color:#6DB386;font-size:14.7px;margin-top:8px}.fld{background:#0E1D13;padding:9px 14px;color:#6DB386;flex:1}
.ph{width:500px;height:940px;position:relative;font:18.7px/1.25 M;color:#A6EDB8}.ph>i{position:absolute;width:120px;height:120px;border-radius:44px;background:#E8752A}
.ru{position:absolute;inset:6px;background:#242527;border-radius:40px;padding:10px}.be{background:#D9CFB8;border-radius:30px;padding:3px;height:100%}.bl{background:#070809;border-radius:27px;padding:18px 6px 6px;height:100%}
.gl{height:100%;background:#07110B;border-radius:20px;display:flex;flex-direction:column}.gl .t{padding:10px 12px;flex:1}.gl .a{margin:0 12px 12px}.gl .f{padding:8px 12px}.gl .k{padding:0 12px 14px}`;
const D = (text, kind = '') => `<span class="d ${kind}">${text}</span>`;
const you = text => `<div class=u>&gt; ${text}</div>`, used = (...calls) => `<div class=x>${calls.map(c => `* ${c} [+]`).join('\n')}</div>`, said = text => `<div>${text}</div>`;
const allow = (tool, text) => `<div class=a><span class=u>ALLOW?  ${tool}</span>\n${text}<div class=row style="margin-top:12px">${D('F1&nbsp; Yes', 'go')}${D('F2&nbsp; No')}${D(`F3&nbsp; Always allow ${tool}`)}${D('F4&nbsp; YOLO mode: allow everything', 'z')}</div><div class=n>Always and YOLO mode last until you close the game.</div></div>`;
const IDLE = '<span class=x>Enter: send&nbsp;&nbsp; Shift+Enter: new line&nbsp;&nbsp; Page Up/Down: scroll&nbsp;&nbsp; Esc: close</span>', WAITS = '<span class=u>Waiting for you. Esc closes this window so you can look around; the question waits.</span>';
const shell = (about, buttons, body) => [1120, null, `<div class=w><div class=h><i></i>FACTORY VIBECODER<em>${about}</em>${[...buttons, '×'].map(b => `<b>${b}</b>`).join('')}</div><div class=s>${body}</div></div>`, 1.5];
const chat = (cost, lines, ask = '') => shell(`claude-haiku-5-5&nbsp; about $${cost} (estimate)`, ['New chat', 'Chats', 'Settings'],
  `<div class=t>${lines.join('')}</div>${ask}<div class=f>${ask ? WAITS : IDLE}</div><div class=k><span class=u>&gt;</span><div class=in>Ask, or tell it what to build</div>${ask ? D('Stop', 'z') : D('Send', 'go')}</div>`);

const WHO = ['Claude', 'Free: on this computer', 'Free: OpenRouter', 'Another AI'];
const part = (name, body) => `<div class=l>${name}</div><div class=row>${body}</div>`;
const key = (hint, origin) => `<span class=fld>${hint}</span></div><div class=n>Sent only to ${origin}. Kept as plain text on this computer, so don't share the file: C:/.../FactoryGame/Saved/FactoryVibecoder/...`;
const settings = (who, intro, body) => shell('', ['Back to the chat'], `<div style="padding:18px 24px"><div class=i>${intro}</div>${part('WHO TO TALK TO', WHO.map((w, i) => D(w, i === who ? 'go' : '')).join(''))}${body}
  <div style="border-left:6px solid #1E4A2E;padding-left:16px;margin-top:20px">What is sent to the AI: what you type, what its tools read from your factory (names on signs too), and a picture of your screen when it uses look. It goes straight from your game to the AI you choose, and that provider may bill you. Nothing goes to the maker of this mod. Your last chats are kept on this computer, as plain text; delete them under Chats.</div>
  <div class=row style="margin-top:16px">${D('Ask before every change again (forgets Always and YOLO mode)')}</div><div class=row style="margin-top:20px">${D('Save and vibe', 'go')}<span class=x style="font-size:16px">Unofficial: not affiliated with Coffee Stain or Anthropic.</span></div></div>`);

const TERMINAL = [render('terminal'), 0, 0, 100], PHONE = [render('phone'), 98, 0, 44];
await draw({
  'banner.png': banner({name: 'Factory Vibecoder', tagline: 'An AI in your factory. It asks before it builds.', floor: '#F6B27A', ink, models: [TERMINAL, PHONE], modelsLeft: 1090}),
  'logo.png': logo([TERMINAL]),
  'lineup.png': lineup(ink, [[render('terminal'), 'Vibe Terminal', '10 Iron Plate, 5 Cable, 20 Wire. 5 MW'], [render('terminal-back'), 'The back', 'No user-serviceable parts inside'], [render('phone'), 'Vibe Phone', '5 Iron Plate, 5 Cable. No power needed'], [render('phone-back'), 'The back', 'Rated for drops and opinions']], {columns: 2, picture: 330}),
  'chat-diagnose.png': chat('0.0061', [you('why is my iron plate line so slow?'), used('machines(recipe: Iron Plate)', 'inspect(id: m12)', 'inspect(id: m7)'),
    said(`<span class=i>One Smelter is feeding three Constructors.</span> They want 90 Iron Ingot a minute between them, and <span class=c>m7</span> makes 30.\n\n• <span class=c>m12</span> gets the ingots first and runs at 100%\n• <span class=c>m13</span> and <span class=c>m14</span> mostly wait\n\nTwo more Smelters fix it, if your ore belt brings 90 a minute. Want them as a blueprint?`)]),
  'chat-allow.png': chat('0.0093', [you('make m13 do rods instead'), used('recipes(item: Iron Rod)'), said(`<span class=c>m13</span> can do that. It takes the same ingots, so the belt stays as it is.`)], allow('set_recipe', 'Change Constructor m13 from "Iron Plate" to "Iron Rod". 20 Iron Ingot from inside it goes to the player\'s inventory.')),
  'chat-blueprint.png': chat('0.0318', [you('design me a two-storey hall that makes iron plates, with a door and a lift between the floors'), used('plan_production(item: Iron Plate, per_minute: 40)', 'blueprint(name: Plate hall, parts: 9, links: 11, halls: 1)'),
    said(`<span class=i>"Plate hall" is in your build gun.</span> Smelters downstairs, Constructors upstairs, one lift between them.\n\nBring 60 Iron Ore a minute to the near side, by the door, and connect one power line to the pole there. Turn it with the mouse wheel, then click.`)]),
  'chat-plan.png': chat('0.0040', [you('what do I need for 30 iron plates a minute?'), used('plan_production(item: Iron Plate, per_minute: 30)'),
    said(`<span class=i>45 Iron Ore a minute, and four machines:</span>\n\n• 2 Smelters at 75%, for the ingots\n• 2 Constructors at 75%, for the plates\n\nOne Mk.1 belt carries all of it.`)]),
  'chats.png': shell('claude-haiku-5-5&nbsp; about $0.0318 (estimate)', ['New chat', 'Back to the chat'], `<div style="padding:16px 24px 20px"><div style="margin-bottom:14px">Click one to go on with it. The AI then gets a short version of it with your next message.</div>${[
    ['design me a two-storey hall that makes iron plates, with a door and a lift', 'this chat', 'Grass Fields', 'u'], ['why is my iron plate line so slow?', '35 minutes ago', 'Grass Fields', 'i'], ['Will I blow a fuse?', '5 hours ago', 'Grass Fields', 'i'], ['Look at this and roast my spaghetti.', '3 days ago', 'Old Spaghetti', 'i']]
    .map(([title, when, save, color]) => `<div style="display:flex;gap:8px;margin-bottom:8px"><div style="flex:1;background:#15251A;padding:8px 14px"><div class=${color}>${title}</div><div class=x style="font-size:14.7px;margin-top:4px">${when}&nbsp; ${save}</div></div><div class=d style="width:92px;display:flex;align-items:center;justify-content:center">Delete</div></div>`).join('')}</div>`),
  'settings-claude.png': settings(0, 'Bring your own key. The game talks to Claude directly, and Anthropic bills you for what you use. Haiku is the cheap one: a simple question is usually under a cent.',
    part('MODEL: the first is the smartest, the last the cheapest', D('claude-opus-5-6') + D('claude-sonnet-5-6') + D('claude-haiku-5-5', 'go')) + part('API KEY', key('Paste your key here (Ctrl+V). Make one at platform.claude.com, scoped to one workspace', 'https://api.anthropic.com'))
    + part('STOP AND ASK ME AFTER SPENDING THIS MUCH, IN US DOLLARS (until the game closes; an estimate)', '<span class=fld style="flex:none;width:240px;color:#E4FFEA">1.00</span>')),
  'settings-ollama.png': settings(1, 'Free, and nothing leaves your computer: the AI runs on it, in an app called Ollama. It shares the graphics card with the game, so both may get slower. A small AI is also wrong more often.',
    `<div class=l>MODEL</div><div class=u style="margin-bottom:10px">Ollama is running, but has no model yet. Download one here.</div><div class=row>${D('Download qwen3.5:4b (3.3 GB)', 'go')}${D('Look again')}</div>`),
  'settings-openrouter.png': settings(2, 'Free with a free key from openrouter.ai: 50 requests a day, and one question often takes 2 to 5. Whoever runs a free model may keep what you send and train on it.',
    part('MODEL', D('google/gemma-4-31b-it', 'go') + D('Look again')) + part('API KEY', '<span class=fld>Paste its key here (Ctrl+V). An AI on this computer may need none</span>') + '<div class=n>Make one at openrouter.ai/keys. No card is needed.</div><div class=n>Sent only to https://openrouter.ai. Kept as plain text on this computer, so don\'t share the file: C:/.../FactoryGame/Saved/FactoryVibecoder/...</div>'
    + part('STOP AND ASK ME AFTER THIS MANY TOKENS (until the game closes)', '<span class=fld style="flex:none;width:240px;color:#E4FFEA">500000</span>')),
  'phone-chat.png': [500, 940, `<div class=ph><i style="left:0;top:0"></i><i style="right:0;top:0"></i><i style="left:0;bottom:0"></i><i style="right:0;bottom:0"></i><div class=ru><div class=be><div class=bl><div class=gl>
    <div style="padding:10px 12px;border-bottom:2px solid #1E4A2E"><div class=row style="flex-wrap:nowrap"><span style="width:14px;height:14px;background:#E8752A"></span><span class=i style="flex:1;font-size:17.3px">FACTORY VIBECODER</span>${D('×')}</div><div class=x style="font-size:16px;margin:4px 0 8px;white-space:nowrap">claude-haiku-5-5&nbsp; about $0.0047 (estimate)</div><div class=row>${D('New chat')}${D('Chats')}${D('Settings')}</div></div>
    <div class=t>${you('What am I looking at?')}${used('inspect()', 'look()')}${said('<span class=i>A Constructor with nothing to do.</span> It is set to Screws, and its input belt is empty: the Constructor behind it makes plates, not rods.')}${you('make that one do rods then')}</div>
    ${allow('set_recipe', 'Change Constructor m21 from "Iron Plate" to "Iron Rod".')}<div class=f>${WAITS}</div><div class=k><div class=in>Point, and ask about it</div>${D('Stop', 'z')}</div></div></div></div></div></div>`, 1.5],
}, css);
