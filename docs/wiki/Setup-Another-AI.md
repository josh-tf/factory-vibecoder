# Setup: another AI

For any service or program that speaks the OpenAI chat format, such as LM Studio or llama.cpp on your computer, or another provider online.

1. Open the terminal's **Settings** and pick **Another AI**.
2. Fill in the **address**, up to and without `/chat/completions`. For example `http://localhost:1234/v1` for LM Studio.
3. Fill in the **model's name**, as its provider writes it.
4. Paste its key, if it needs one.
5. Press **Save and vibe**.

## It has to be able to

- use tools (often called function calling)
- stream its answers
- take a context of 16,000 tokens or more. For a program on your own computer that is usually a setting you raise yourself
- see pictures, if you want the `look` tool to be of use
