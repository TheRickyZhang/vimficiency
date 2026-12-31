# CI and the benchmark dashboard

Hosted runners check correctness and publish the latest VimGolf comparison from `main`. The self-hosted machine measures performance and deploys the dashboard. For failures, start with the affected [CI job](../.github/workflows/bench.yml), [release build](../.github/workflows/release.yml), [docs deployment](../.github/workflows/docs-deploy.yml) or [benchmark run](../.github/workflows/bench-main.yml).

## Running benchmarks

Use Release for a private comparison. On the published timeline, concurrent workloads can inflate a point. The runner changed from Linux to a MacBook at `5c4a5be5` and back to Linux in November 2026. Compare timings from the same hardware.

```sh
cmake -G Ninja -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DVIMF_DEBUG=OFF \
  -DVIMF_BUILD_TESTS=ON -DVIMF_TRACK_STATES=OFF
cmake --build build-release --target vimfy_benchmarks
./build-release/tests/vimfy_benchmarks --benchmark_filter='EditOpt.*'
```

Unit and Approval times can be compared across commits. For Property and Safety the time budget largely determines elapsed time, so the dashboard reports case coverage. [Timing conversion](../scripts/convert-gtest-timing.ts) · [Coverage conversion](../scripts/convert-gtest-coverage.ts)

## Re-running manually

To publish a missing measurement, run `scripts/bench-local-run.sh <sha> <branch>`. Every run appends to the **shared** timeline, even if the commit already has an entry. A feature branch also publishes its measurements. Manual status and log paths are recorded under `~/.cache/vimficiency-bench/last-status`. [Publisher](../scripts/bench-local-run.sh)

## Self-hosted runner setup

1. Install the tools listed in the dependency preflight in [bench-main.yml](../.github/workflows/bench-main.yml). The service account must be able to find them in its own `PATH`.
2. Open the repository's **Settings → Actions → Runners → New self-hosted runner**. Choose Linux x64, extract the download outside the checkout (for example `~/actions-runner`), then run the registration command as the normal user and add the label `vimficiency-bench`.
3. From the runner directory, install and start the service under the same account.

   ```sh
   sudo ./svc.sh install "$USER"
   sudo ./svc.sh start
   sudo ./svc.sh status
   ```

4. Confirm the runner is **Idle** in Settings, then dispatch **bench-main**. The first build warms the cache. Manual and service runs under the same account can reuse it.

### Recovering registration

If a job waits after an extended shutdown or a repository move, check the service and registration independently.

```sh
cd ~/actions-runner
sudo ./svc.sh status
gh api repos/TheRickyZhang/vimficiency/actions/runners
```

If registration has expired, the local download and service can still be present. Stop the service, remove the stale registration, register with the current repository URL and label, then restart. Use a fresh removal token from `actions/runners/remove-token` if prompted. A fresh registration command is available in Settings. Check for missed commits before appending replacement points.

## Dashboard development

From `web/dashboard/`, run `bun install --frozen-lockfile` and `bun run dev`. Use `bun run build` and `bun run preview` to inspect production output. The local route loaders expect datasets under `public/{edit,motion,composition,tests,vimgolf}/`. Use the CI artifact’s `vimgolf.json` as `public/vimgolf/data.json` for local previews. [Routes](../web/dashboard/src/router.ts) · [Ingestion](../scripts/bench-data.ts)
