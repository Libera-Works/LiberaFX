<p align="center">
  <a href="https://www.youtube.com/watch?v=2ZgtmED3XB4">
    <img src="docs/images/libera-fx-text.webp" width="1100" alt="LIBERA FX, written in particles that drift away and come back">
  </a>
</p>
<h1 align="center">LIBERA FX</h1>
<p align="center"><strong>Author effects in graphs. Play them in-engine.</strong></p>
<p align="center"><sub>The film shows the bundled sample <code>CpuTextReveal</code>, in real time. Click it for the full film on YouTube.</sub></p>

<hr>

<h3 align="center">Hello, new beginning.</h3>
<p align="center">
  <a href="docs/site/images/editor/readme-fireworks-en.png">
    <img src="docs/site/images/editor/readme-fireworks-en.png" width="1100" alt="LIBERA FX with the sample Fireworks: the Effect Graph, and the Inspector of the selected group Launch">
  </a>
</p>
<p align="center">
  <sub>Real-time VFX, reimagined from the ground up—a lightweight, node-driven studio built for clarity, speed, and freedom.</sub>
</p>

<hr>

<h3 align="center">Hello, total control.</h3>
<p align="center">
  <a href="docs/site/images/editor/readme-gpu-kernel-en.png">
    <img src="docs/site/images/editor/readme-gpu-kernel-en.png" width="1100" alt="The whole Update stage that moves and fades the glitter of the sample GpuFireworks on the GPU: math nodes between the values of a particle and what is written back">
  </a>
</p>
<p align="center">
  <sub>From Signals and curves down to visual GPU kernel graphs and attribute writes—control every parameter, every frame, and every particle.</sub>
</p>

<hr>

<h3 align="center">Hello, pure creativity.</h3>
<p align="center">
  <a href="docs/site/images/editor/first-fire-update-en.png">
    <img src="docs/site/images/editor/first-fire-update-en.png" width="1100" alt="How the flames of the sample ReferenceFire move: the reusable groups Drag, Noise Force, Color over Life and Size over Life, wired to one output">
  </a>
</p>
<p align="center">
  <sub>From CPU and GPU particles to reusable groups, turn complex visual ideas into clean node graphs.</sub>
</p>

<hr>

<h3 align="center">Hello, your new buddy.</h3>
<p align="center">
  <a href="docs/site/images/editor/readme-chat-en.png">
    <img src="docs/site/images/editor/readme-chat-en.png" width="1100" alt="LIBERA FX editor with the Fireworks node graph and, beside it, the AI Chat panel with an example conversation">
  </a>
</p>
<p align="center">
  <sub>AI-native with built-in <strong>MCP</strong> and in-editor <strong>AI Chat</strong>—ready to inspect graphs, propose edits, and build alongside you.</sub>
</p>
<p align="center">
  <sub>The picture shows a recorded example conversation, played back by a test adapter. The AI Chat panel comes with an OpenAI-compatible adapter; others are added as extensions. Claude works with the editor today through MCP, with Claude Code: see the <a href="docs/site/mcp-guide.md">MCP guide</a>.</sub>
</p>

<hr>

<h3 align="center">Build from source</h3>

Needs the .NET 10 SDK, CMake 3.16 or later and a C++17 compiler (Visual Studio 2022 with C++ on Windows). The editor build also builds the native runtime.

```
dotnet run --project Editor/LiberaFx.csproj -c Release
```

If the editor stops at start with `No precompiled XAML found for LiberaFx.App`, the XAML was not compiled into the build: delete the `bin` and `obj` folders and build again with `dotnet build Editor/LiberaFx.csproj`. Visual Studio's build acceleration causes this and is turned off in the project.

To use the Unreal plugin from these sources, choose **File → Install into an Engine Project…** in the editor, or link it into your project on the command line (Python 3.11 or later). Unreal builds it when you open the project, and `git pull` updates it:

```
python Plugins/Unreal/Install-LiberaRuntimeForUnreal.py --project-path "C:/YourProject/YourProject.uproject" --link
```

<hr>

<h3 align="center">Unity · Unreal Engine · Godot</h3>

<p align="center">
  <a href="docs/site/engine-integration.md#platforms">Supported platforms</a>: desktop today (phones and the web are not supported yet).
</p>

<p align="center">
  <a href="https://github.com/Libera-Works/LiberaFX/releases">Downloads</a> ·
  Documentation for the latest release:
  <a href="https://libera-works.github.io/LiberaFX/" lang="en">English</a> /
  <a href="https://libera-works.github.io/LiberaFX/ja/" lang="ja">日本語</a>
  (<a href="https://libera-works.github.io/LiberaFX/dev/">unreleased main</a>) ·
  <a href="LICENSE">MIT License</a> ·
  <a href="THIRD-PARTY-NOTICES.txt">Third-party notices</a>
</p>
