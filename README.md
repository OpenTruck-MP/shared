# opentruck shared

The files the [client](https://github.com/OpenTruck-MP/client) and [server](https://github.com/OpenTruck-MP/server) both need. Each of them has this repo as a submodule in `shared/`, so you don't have to clone it yourself to build one.

## What's in it

- `otp.h`: the network protocol
- `PROTOCOL.md`: the same in words, enough to write your own client or bot
- `otvalid.h`: the checks on what players send
- `games.h`: what's different between ATS and ETS2
- `hex.h`: hex helpers
- `password.h`: the server password check
- `plugin_client_api.h`, `plugin_msg.h`: the client plugin API and plugin messages
- `cmake/git_rev.cmake`: writes the build id
- `tools/`: scripts that download Luau, LuaBridge3 and Monocypher (they go into the repo that has this one as a submodule)

The website's `check-docs` script also reads `otp.h`.

## Changing something

A change to `otp.h` can break the client, the server or both. Build both before you send it, change `PROTOCOL.md` too and run `python tools/check_protocol.py`.

## License

GPL v3. The libraries the scripts download have their own licenses: [Luau](https://github.com/luau-lang/luau) and [LuaBridge3](https://github.com/kunitoki/LuaBridge3) are MIT, [Monocypher](https://github.com/LoupVaillant/Monocypher) is BSD 2-clause or CC0.
