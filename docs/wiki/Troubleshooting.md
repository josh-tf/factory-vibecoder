# Troubleshooting

| It says or does | Do this |
| --- | --- |
| NO POWER | Give the terminal 5 MW, or use the [Vibe Phone](Vibe-Phone) |
| The AI's server did not accept the key | Paste the key again in Settings. Check that the right AI is picked |
| That key is for a whole organization | Create one at platform.claude.com with its scope set to one workspace |
| There is no credit left | Add some with your provider |
| That was too much for now | You reached a limit. On OpenRouter's free models: 20 requests a minute, 50 a day |
| Ollama isn't running on this computer | Start Ollama, then press **Look again** |
| The chat has grown too long | Press **New chat** |
| It forgot a detail from earlier in a long chat | Say it again. In a long chat the AI gets only a short version of the older part |
| It talks about things that aren't there, in an old chat | Ask it to look again. The factory may have changed since, or it was another save |
| The AI can't be reached | Check your connection, and the address in Settings |
| It says it did something, but nothing changed | Small models do that. Look for the tool's line in the chat: without one, nothing happened. Try a smarter model |
| It can't find "this" | Use the phone, and point at the thing |
| A blueprint keeps failing | Ask for something smaller, or pick a smarter model |

## Reporting a bug

[Open an issue](https://github.com/josh-tf/factory-vibecoder/issues) with:

1. what you asked and what happened
2. which AI and model
3. single player, or on a server
4. `FactoryGame.log`, from `%LOCALAPPDATA%\FactoryGame\Saved\Logs`

**Never post your key**, or the file `keys.json`.
