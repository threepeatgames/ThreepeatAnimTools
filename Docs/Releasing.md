# Building and releasing Tatools

Tatools is developed on `main` only and built for every engine listed in
[`Scripts/engines.json`](../Scripts/engines.json). There are no per-engine branches any more;
the old `ue54`/`ue55`/`ue56` branches and `REL2_0_1_UE5x` tags are kept for history.

## Supporting a new engine version (e.g. 5.10)

1. Install the engine with the Epic Games Launcher on the build PC, and the Visual Studio version its
   release notes ask for (UE 5.9 needs Visual Studio 2022 17.14 or newer; Epic recommends 2026).
2. Add it to `Scripts/engines.json`.
3. Build it once by hand: `.\Scripts\Package.ps1 -EngineVersion 5.10`
4. If it does not compile, fix the code on `main`. Where the engine API changed, keep both
   versions working with the macro in `Source/ThreepeatAnimTools/Private/TatoolsCompat.h`:

   ```cpp
   #if TATOOLS_UE_AT_LEAST(5, 10)
       NewApi();
   #else
       OldApi();
   #endif
   ```

5. Open a test project in the new engine and click through the picker and each Curve Editor filter.
6. Commit, then release as below.

Dropping an old engine is just removing it from `engines.json`.

> The `Content` folder was last saved in 5.6. Assets saved in a newer engine cannot be opened in an
> older one, so **re-save Content in the oldest engine in the list**. If you save it in 5.8, drop
> 5.6 and 5.7 from `engines.json`.

## Releasing

```bash
python Scripts/repo_tools.py bump 2.2.0   # sets the .uplugin version and adds a CHANGELOG section
# write the CHANGELOG entries, commit, push to main
git tag v2.2.0
git push origin v2.2.0
```

Pushing the tag runs `.github/workflows/release.yml`, which:

1. Checks the tag matches the `.uplugin` `VersionName` and CHANGELOG has an entry for it.
2. Builds every engine in `engines.json` on the self-hosted runner.
3. Creates the GitHub Release with two zips per engine and the CHANGELOG section as notes:
   - `ThreepeatAnimTools-2.2.0-UE5.8-Win64.zip`: compiled plugin for users.
   - `ThreepeatAnimTools-2.2.0-UE5.8-Fab.zip`: source only, for Fab.

If any engine fails to build, nothing is published. Fix it, delete the tag
(`git push --delete origin v2.2.0 && git tag -d v2.2.0`), and tag again.

**Fab** has no upload API: upload each `-Fab.zip` from the release by hand in the Fab
publisher portal, selecting the matching engine version.

### Building by hand, without GitHub Actions

```powershell
foreach ($e in '5.6','5.7','5.8','5.9') { .\Scripts\Package.ps1 -EngineVersion $e }
```

Zips appear in `Build\`. Add `-StrictIncludes` to also catch missing `#include`s (slower).
The script finds each engine through `UE_5_8_ROOT`-style environment variables, the Epic Games
Launcher registry entry, or `C:\Program Files\Epic Games\UE_5.8`, in that order. Pass
`-EngineDir` to override.

## One-time setup: the build runner

GitHub's own machines cannot run Unreal Engine, so builds run on a Windows PC you own that has
the engines installed.

1. On GitHub: **Settings → Actions → Runners → New self-hosted runner → Windows**, and follow the
   commands it shows on the build PC.
2. When asked for labels, add `unreal` (it also gets `self-hosted` and `Windows`).
3. Install it as a service so it runs without you logged in, and make sure Visual Studio with the
   "Game development with C++" workload and every engine in `engines.json` are installed.
4. **Security:** this repository is public. `build.yml` already refuses to build pull requests from
   forks, so strangers' code never runs on your PC. Also set
   **Settings → Actions → General → Fork pull request workflows → Require approval for all external contributors**.

`checks.yml` (descriptor, version, CHANGELOG, no committed build output) runs on GitHub's
machines and needs no setup.
