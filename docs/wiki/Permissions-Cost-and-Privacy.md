# Permissions, cost and privacy

## Permissions

Before each change you see what it will do, and pick:

| | |
| --- | --- |
| **F1 Yes** | this once |
| **F2 No** | and it hears that you said no |
| **F3 Always allow** | this kind of change, until you close the game |
| **F4 YOLO mode** | every change, until you close the game |

To take back Always and YOLO mode: **Settings** > **Ask before every change again**.

![The question before a change](https://raw.githubusercontent.com/josh-tf/factory-vibecoder/main/docs/media/chat-allow.png)

## Cost

- The mod is free and gets nothing from any provider. A paid AI is billed to you by its provider.
- The window's top line shows an estimate for this session. Your provider's own page has the real number.
- It stops and asks at $1 a session with Claude, or 500,000 tokens with others. Change that in Settings.
- Long chats cost more, as every question sends the whole chat again.

## Privacy

- **Sent to the AI you picked:** what you type, what the tools read from your factory (names on signs too), and a picture of your view when it uses `look`. Only while it is answering you.
- **Your key** is kept as plain text on your computer, in `%LOCALAPPDATA%\FactoryGame\Saved\FactoryVibecoder\keys.json`. Settings shows the exact place. It is sent only to the address it belongs to. It is never in a save, a log or sent to the game's server.
- **To remove a key:** Settings > **Forget key**, and delete it at your provider too.
- The mod has no servers and collects nothing.
