<p align="center">
  <img src="docs/slippy.svg" width="160" alt="Slippy the frog">
</p>

<h1 align="center">Slippy</h1>

<p align="center">Native plug-ins that let AI agents work in Adobe Illustrator and Photoshop,<br>
with a frog that shows you what they're doing.</p>

Slippy puts an MCP server inside the Adobe app itself. An agent (Claude Code,
Codex, Cursor, Gemini...) connects to it over loopback HTTP, and every call
runs on the app's main thread through Adobe's C++ SDK: no ExtendScript, no
bridge process, no Python. Each edit is one undo step named after what it did,
nothing is saved by surprise, no dialog ever blocks, and Slippy's panel shows
each call as it happens in plain English.

| | macOS | Windows (x64, ARM64) | Port | Docs |
|---|---|---|---|---|
| **Slippy for Illustrator** | `Slippy.aip` | `Slippy.aip` | 7331 | [illustrator/](illustrator/README.md) |
| **Slippy for Photoshop** | `Slippy.plugin` + `Slippy.ccx` | `Slippy.8li` + `Slippy.ccx` | 7332 | [photoshop/](photoshop/README.md) |

They're separate installs, each with its own token, and they run side by side.
Slippy for Photoshop's back end is C++ like Illustrator's; its docked panel
(`Slippy.ccx`) is a small UXP plug-in, since Photoshop's C++ SDK can't dock one.
The Windows builds compile in CI but haven't been run in the apps yet.

## Build

**macOS** (Xcode Command Line Tools only), with the SDKs at
`~/Developer/AdobeIllustratorSDK` and `~/Developer/AdobePhotoshopSDK`:

```sh
make                       # Illustrator: build/Slippy.aip
make install               # into Illustrator's Plug-ins (the first time: sudo make install)
make photoshop             # Photoshop: build/ps/Slippy.plugin and its docked panel, build/ps/Slippy.ccx
make install-photoshop     # into Photoshop's Plug-ins/Slippy (make that folder yours once - see photoshop/)
make preview               # the panel and Slippy in a plain window, no Adobe app needed
```

**Windows** (Visual Studio 2022, CMake, Python 3): one CMake project builds
both; leave out an SDK to build just the other plug-in.

```sh
cmake -S . -B build-win -A x64 -DAI_SDK="C:/sdk/AdobeIllustratorSDK" -DPS_SDK="C:/sdk/AdobePhotoshopSDK"   # or -A ARM64
cmake --build build-win --config Release
# -> build-win/illustrator/Release/Slippy.aip, build-win/photoshop/Release/Slippy.8li
```

**Versions.** The version is set in one place, `VERSION` at the repo's root;
both plug-ins, their panels and the docked Photoshop panel take it from there
at build time, and the website shows the latest release. To release: update
`VERSION`, commit, and push the matching `v` tag. CI refuses a tag that doesn't
match `VERSION`.

**CI** (`.github/workflows/build.yml`) builds all four on every push to `main`
and on pull requests: macOS universal (Apple Silicon + Intel; signed with
Developer ID and notarized once the secrets are set, ad hoc until then) and
Windows x64 / ARM64. Download them from the run's artifacts; a `v*` tag
publishes them as a release, and fails unless the macOS secrets below are set
and Gatekeeper accepts the notarized bundles. An ad hoc signed plug-in is
blocked on every other Mac. The SDKs come from
this private repo's `sdk-illustrator-2026` and `sdk-photoshop-2026` releases.

| Setting | What |
|---|---|
| secret `MACOS_CERT_P12` | base64 of the Developer ID Application certificate, exported as a .p12 |
| secret `MACOS_CERT_PASSWORD` | that .p12's password |
| secret `APPLE_API_KEY_P8` | base64 of an App Store Connect API key (.p8, Developer role) |
| secret `APPLE_API_KEY_ID` | that key's Key ID |
| secret `APPLE_API_ISSUER_ID` | the Issuer ID (App Store Connect → Users and Access → Integrations) |
| variable `APPLE_TEAM_ID` | the developer team (GM98GV6S97) |

Notarization uses the API key rather than an Apple ID and app-specific password,
which stop working whenever the Apple ID's password changes.

## Connecting an agent

Click **Copy connection** in Slippy's panel and give the agent what it copies,
`http://127.0.0.1:<port>/mcp/<token>`. Any MCP client takes it as a streamable
HTTP server. Agents get the everyday commands as tools, plus `slippy_find` /
`slippy_call` for the rest and `slippy_batch` to make several calls one undo
step. Scripts can use plain JSON-RPC at `/rpc/<token>` (see `client/`).

## The repo

```
shared/         what both plug-ins use, free of Adobe's SDKs: the HTTP server, MCP, JSON,
                platform glue, crash log, and the frog panel (Cocoa on macOS, GDI+ on Windows)
  resources/    the panel's terminal (xterm.js) and the agents' logos
illustrator/    Slippy for Illustrator: its commands, SDK glue, docked panel, resources
photoshop/      Slippy for Photoshop: its commands, action descriptors, panels
  panel/        the docked panel (UXP), the front end
  uxp/          the earlier UXP + Node version, kept for reference
client/         slippy CLI and Python client (plain JSON-RPC)
tools/          build-time generators (agent logos, the panel's .ccx)
docs/           this page's logo
Makefile        macOS builds        CMakeLists.txt   Windows builds
```
