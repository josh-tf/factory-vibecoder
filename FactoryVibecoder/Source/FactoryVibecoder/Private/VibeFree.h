#pragma once
// Ways to use the mod without paying: Ollama on the player's own computer, and OpenRouter's free models. Both speak the OpenAI chat format, so this
// only finds a model and gets it ready. No key is sent from here. Each Done comes once, on the game thread; Error is a sentence for the player.
#include "CoreMinimal.h"

namespace VibeFree
{
inline const TCHAR *const Ollama = TEXT("http://127.0.0.1:11434"); // not "localhost": Windows may try IPv6 first, where Ollama doesn't listen
inline const TCHAR *const OllamaUrl = TEXT("http://127.0.0.1:11434/v1");
inline const TCHAR *const RouterUrl = TEXT("https://openrouter.ai/api/v1");
/** The one to download for somebody who has none: it can use tools and see pictures. */
inline const TCHAR *const Suggested = TEXT("qwen3.5:4b");
/** Of OpenRouter's free ones, the one to start with while it is there: it uses tools and sees pictures. */
inline const TCHAR *const RouterFirst = TEXT("google/gemma-4-31b-it:free");
/** Our copies of a model end in this. */
inline const TCHAR *const Suffix = TEXT("-vibe");
/** Ollama gives 4096 tokens on most computers, and our tools alone take 6000. More costs video memory. */
constexpr int32 Context = 24576;

/** What a list of models (GET .../models) has for us. Of OpenRouter's only free ones that can use tools, those that see pictures first. */
TArray<FString> Usable(const FString &Json);
void List(const FString &Url, TFunction<void(TArray<FString> Models, FString Error)> Done);
/** Makes a copy of a model in Ollama that remembers Context tokens; it takes no disk space of its own. */
void Widen(const FString &Host, const FString &Model, TFunction<void(FString Made, FString Error)> Done);
/** Lets Ollama download a model. Takes minutes, and goes on when the window is closed. */
void Download(const FString &Host, const FString &Model, TFunction<void(FString Error)> Done);
} // namespace VibeFree
