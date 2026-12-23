<p>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/readme/wordmark-dark.svg">
    <img src="assets/readme/wordmark.svg" alt="FRAGMENT" width="439">
  </picture>
</p>

# GPU frames from a Houdini renderer, with no copies.

FRAGMENT is an experiment in handing render layers from Vulkan to Copernicus and CUDA without sending them through the CPU.

<br>

<a href="#01-run-it"><img src="assets/readme/run-the-free-check.svg" alt="Run the free check" height="64"></a>

<sub>Experimental · Needs Node.js, Python 3 and Bash. No API key.<br>The GPU work targets Windows 11, Houdini 21 and an RTX 4090. The December preview is for Houdini 22.</sub>

<br>

> [!WARNING]
> **The full run spends money and writes code.** It sends AI agents to work on your checkout with your own Anthropic API key. Start with the free check.

<br>

| Go to | When you want to |
|:---|:---|
| **[01 Run it](#01-run-it)** | See the harness prove itself, or start the agents |
| **[02 Where it stands](#02-where-it-stands)** | Know what is proven and what isn't |
| **[03 Reference](#03-reference)** | Find the rules, the code and the release |

<img src="assets/readme/section-1.svg" alt="Section 1 of 3" width="100%" height="80">

## 01 Run it

**1. Run the free check**

```bash
git clone https://github.com/JosephOIbrahim/FRAGMENT.git
cd FRAGMENT
npm install
npm run smoke
```

The last line should read `SMOKE: ALL PASS`. This tests the harness only. It doesn't render anything, but if `vulkaninfo` is installed, it has to be able to find your GPU.

<br>

**2. Start the agents**

This step costs API credit. You also need CMake, a C++ compiler and the Vulkan SDK. In Git Bash, from the same folder:

```bash
export ANTHROPIC_API_KEY="your-key"
npm run run
```

**A fresh clone starts at M1 and pays for it again,** because the record of finished milestones stays on the computer that ran them. After that, it picks up where it stopped.

<br>

<details>
<summary><strong>Run it in the background from PowerShell</strong></summary>

<br>

```powershell
$env:ANTHROPIC_API_KEY = "your-key"
& "C:\Program Files\Git\bin\bash.exe" -c 'nohup npm run run > run.log 2>&1 & echo $! > run.pid; echo LAUNCHED'
```

**Watch it:** `Get-Content run.log -Wait`

**Stop it:** `& "C:\Program Files\Git\bin\bash.exe" -c 'kill $(cat run.pid)'`

Plain `bash` in PowerShell can open WSL, which is the wrong one. Use the full path to Git's `bash.exe`.

</details>

<img src="assets/readme/section-2.svg" alt="Section 2 of 3" width="100%" height="80">

## 02 Where it stands

**The hard part works.** Image data moved from Vulkan to CUDA on an RTX 4090 and came out bit for bit the same.

| Milestone | Status |
|:---|:---|
| **M1** Harness self-test | Passed |
| **M2** Vulkan to CUDA, no copies | Passed |
| **M3** Export from the Houdini renderer | Test ready, not run |
| **M4** Copernicus node | Not started |
| **M5** Live layers from a moving viewport | Not started |
| **M6** TensorRT style node | Not started |
| **M7** SYNAPSE telemetry | Not started |
| **M8** Look and controls | Left to a person |

<br>

```mermaid
flowchart TD
    accTitle: How a milestone gets built
    accDescr: You write the test. An agent writes the code. A script runs your test with a fresh seed. If it passes, the work is merged to the integration branch.
    A["You write<br/>the test"] --> B["An agent<br/>writes code"]
    B --> C["A script runs<br/>your test"]
    C --> D["Pass: merged to<br/>integration"]
    classDef default fill:#CFCFCF,stroke:#0A0A0A,stroke-width:1.5px,color:#0A0A0A
    classDef software fill:#FF7759,stroke:#0A0A0A,stroke-width:2.5px,color:#0A0A0A
    class B,C,D software
    linkStyle default stroke:#808080,stroke-width:2px
```

<sub>Orange is FRAGMENT. Gray is you. A failed test sends the agent back with a diagnosis, for up to six rounds.</sub>

<br>

**Scripts decide, not AI.** The agents can't edit their own tests, and every check uses a fresh random seed.

<img src="assets/readme/section-3.svg" alt="Section 3 of 3" width="100%" height="80">

## 03 Reference

| Page | What it holds |
|:---|:---|
| **[Full guide](docs/guide.md)** | The trust rules, the repository map and why version 2 exists |
| **[Build spec](specs/build-spec.md)** | What each test must prove |
| **[Operating contract](CLAUDE.md)** | The rules every agent reads first |
| **[Houdini 22 preview](https://github.com/JosephOIbrahim/FRAGMENT/releases/tag/v2026.12.0-alpha.1)** | Source for the frame transport used with CarWash |
| **[`integration` branch](https://github.com/JosephOIbrahim/FRAGMENT/tree/integration)** | The merged M1 and M2 work, and the CarWash renderer code |

**[Report a problem](https://github.com/JosephOIbrahim/FRAGMENT/issues)**

### License

**There is no license file, so default copyright applies.**
