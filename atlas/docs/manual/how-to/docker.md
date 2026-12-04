# Docker and Containers

SHIRE uses containers for both compilation and runtime isolation.
The top level Makefile is the supported entry point for normal development.

## Build image

The default build image is `ghcr.io/voyagertechnologies-public/shire-base:0.0.0`.
It contains GCC 14 and LCOV with branch and MC/DC support.
The build image recipe is `tools/Dockerfile.base`.
When `.container.stamp` needs rebuilding, `make container` builds the SHIRE development image and four package-only dependency images from this checkout.
Set `BUILD_IMAGE` to a different tag to keep the local build separate from the published tag.
The stamp avoids repeating that work until a dependency Dockerfile, `tools/requirements.txt`, the Yamcs POM, or the viewer package manifest changes.
Changing `BUILD_IMAGE` alone does not invalidate the stamp.
Remove `.container.stamp` or run `make -B container` when the selected image must be resolved again.

The base and native-runtime recipes use `tools/` as their build context.
The base recipe reads `tools/requirements.txt` for the build image's Python dependencies.
The 42 recipe is `tools/Dockerfile.42`, with its matching `tools/Dockerfile.42.dockerignore`.
Its build context remains the repository root so it can copy 42 sources, defaults from `cfg/42_shire_config/`, and rendered inputs from `build/<mission>/42_config/`.
Yamcs and component Docker recipes remain with their subsystems.

Use the same image interactively with:

```bash
make debug
```

The repository is mounted at the same absolute path and the container runs with the host UID/GID.
The debug container also receives the message queue, real time priority, and `SYS_NICE` settings used by the FSW build.

## Public images and registry access

The five dependency images are public packages under `ghcr.io/voyagertechnologies-public/`: `shire-base`, `shire-native-runtime`, `shire-viewer-base`, `shire-yamcs`, and `shire-yamcs-runtime`.
A public source repository does not make its GHCR packages public, so each package carries its own visibility setting.

The standard workflows need no GHCR login, personal access token, or package access approval.
This holds for local builds and for the CI workflow in a fork or mirror, including pull requests from forks.
The CI job containers pull the build image anonymously and use no `container.credentials`.
Do not add credentials to a job that uses a public image, because a downstream `GITHUB_TOKEN` has no rights on the upstream packages and the pull then fails with `403 Forbidden`.

A fork that maintains its own public copy of the build image can set the `SHIRE_BUILD_IMAGE` repository variable under Settings, Secrets and variables, Actions, Variables.
CI uses that image for its job containers and falls back to the upstream `shire-base` tag when the variable is unset or empty.
For local builds, `BUILD_IMAGE` plays the same role.

Fork and mirror runs skip the Codecov upload, which only the upstream repository performs.
The builds, tests, and coverage artifacts still run.

Anyone who publishes the images checks anonymous access as part of the release.
The final steps in each image's Dockerfile header make the package public and then run this from the repository root:

```bash
tools/check-public-images.sh --pull
```

The script uses an empty Docker configuration, so stored credentials cannot hide a package that is still private.
Without `--pull` it reads only the manifests and confirms the `linux/amd64` and `linux/arm64` platforms, which leaves locally built images untouched.
With `--pull` it also pulls each image, which replaces a local build of the same name.

## Offline source builds

Run `make container` once while connected to prepare five local images: the SHIRE compiler/orchestrator, shared native runtime libraries, lockfile-matched viewer build environment, pre-resolved Yamcs Maven build environment, and Yamcs JRE runtime dependencies.
After that, `make` builds the mission-specific images with Docker networking disabled.
The viewer uses installed packages from its locked base, Maven runs in offline mode, and no runtime Dockerfile installs packages.
A source change can therefore be rebuilt without network access as long as the dependency manifests and base Dockerfiles have not changed.
If one of those inputs changes, refresh the images with `make container` while connected.

To transfer the minimum dependency-image set to another machine of the same architecture, use:

```bash
make container-export FILE=/tmp/shire-dependencies.tar
# Copy the tarball and the full source checkout, including submodules, to the offline machine.
make container-import FILE=/tmp/shire-dependencies.tar
make
```

`container-import` verifies all five images, checks the Python requirements, viewer package manifest, and Yamcs POM against their embedded baselines, then records the local container stamp.
The bundle contains build dependencies only and contains no mission-specific images or Yamcs archive data.
The image archive can be large, so keep it outside the repository.

`make container-use-local` runs the same verification on images that are already loaded, for a host that received them another way, and `container-import` calls it.


## Generated compose files

`make cfg` writes compose files under the active mission directory:

* `build/<mission>/shire-compose.yaml` for the DRM
* `build/<mission>/cli-compose.yaml` for the focused component CLI

For the default DRM, these are `build/drm/shire-compose.yaml` and `build/drm/cli-compose.yaml`.

The DRM contains 42, GSW, Server, Director, CryptoLib, and FSW services.
The CLI contains 42, Server, Director, and the selected component CLI.
The Director loads the mission's configured component simulators, including consumers wired to EPS.
`make cli` builds these simulators together so power mappings never reference an omitted device.
The component simulator libraries run inside the Director rather than as separate services.

`make cfg-compose-only` re-renders only the two compose files and skips the build time outputs, which is what `tools/shire-scenario.py --no-build` uses for a prebuilt image.

Build and start the DRM with:

```bash
make
make start
```

`make start` uses the existing `build/active.yaml` and generated DRM Compose file.
It does not regenerate configuration or rebuild images.

Build and start the focused CLI environment with:

```bash
make cli
make cli-start
```

`make cli-start` runs `make cfg` before starting the generated CLI Compose file.
Stop either environment with:

```bash
make stop
```

Do not run the DRM and focused CLI environment at the same time for one spacecraft.
They reuse explicit container names, the spacecraft network, and the Simulith IPC volume.
A Monte Carlo campaign trial is the one deliberate exception to running multiple DRM-shaped stacks for the same mission and spacecraft at once, and it avoids this exact collision by construction rather than by the operator's own care.
See "Monte Carlo campaign trials" below.

## Inspect the DRM

For the default DRM:

```bash
docker compose -f build/drm/shire-compose.yaml ps
docker compose -f build/drm/shire-compose.yaml logs --tail 200
docker compose -f build/drm/shire-compose.yaml logs -f shire-director
```

The Director and FSW print their Simulith logs only when `log_mode` in `build/active.yaml` is `stdout`, `file`, or `both`.
The generated default is `none`, so set `log_mode: stdout` and run `make cfg` first (see [Change the active target](configuration.md#change-the-active-target)).
The Server always logs to stdout.

Compose service names such as `shire-director` are stable within the generated file.
Explicit container names vary by mission or spacecraft, so prefer Compose commands when possible.
The 42 and GSW services set `attach: false`, so their logs are not attached to normal `docker compose up` output.
Use the generated Compose file when those services need inspection:

```bash
docker compose -f build/drm/shire-compose.yaml logs shire-42 shire-gsw
```

Compose `depends_on` entries provide creation and startup order only.
They do not prove that a dependency is ready to exchange data.
Use service health, logs, and application status when diagnosing startup timing.

## Runtime images and storage

The build creates mission and spacecraft tagged runtime images for 42, Director, Server, FSW, GSW, and CryptoLib.
Component CLI images use the component name.
The SHIRE development base compiles native programs but is not carried into those DRM runtime images.
42, Director, Server, FSW, and CryptoLib share a Debian slim dependency base with ZeroMQ and libgcrypt, avoiding package installs during mission image builds.
Yamcs uses a pinned Java 21 JRE dependency base with Python and curl for timeline setup and health checks.
The viewer build uses Node 24 LTS.
The Yamcs build uses Maven 3.9 and Java 21.
Both build tools stay out of the GSW runtime image.
The runtime build uses the prepared local dependency images and the Dockerfiles in this checkout.

Build-stage base images are pinned by digest and the viewer dependency tree is locked and the Python top-level dependencies are pinned.
To refresh them, update the pins and lockfile, build the images locally, then run the Simulith, Yamcs, and full-stack checks before publishing new image tags.
`make container` does not automatically pull newer packages into an unchanged image.
Update its Dockerfile or dependency pins to trigger a rebuild.
42 model data stays in the 42 image, while Simulith images contain only their own binaries and selected component libraries.

The generated DRM Compose file defines:

* `simulith_ipc_<spacecraft>` is mounted at `/tmp` in 42, Server, Director, CryptoLib, and FSW for Simulith and 42 IPC files.
* A per-run `shire-yamcs-archive-<run-id>` volume is mounted at `/app/yamcs-data` in GSW for telemetry archives, buckets, timelines, displays, stacks, CFDP files, and other Yamcs state.

The focused CLI Compose file defines only the Simulith IPC volume.
Docker Compose can prefix the physical volume name with its project name, so inspect the resolved volumes rather than assuming the logical key is the Docker volume name:

```bash
docker compose -f build/drm/shire-compose.yaml config --volumes
docker volume ls --filter label=com.docker.compose.project
```

The Simulith volume is runtime coordination state rather than an evidence archive.
Every new DRM run receives a persistent, labeled Yamcs archive volume.
See [Visualization and replay](visualization-replay.md) for listing and reopening it.

`make stop` removes containers, transient IPC volumes, and unused Compose networks.
The external Yamcs archive remains available for replay.
A later start allocates a new archive.

### Cleanup effects

| Command | Generated files and images | Volumes | Host wide effects |
| --- | --- | --- | --- |
| `make stop` | Stops both generated Compose environments for the active mission and removes their containers | Retains Yamcs archives, removes transient IPC volumes | Removes the generated Compose networks when unused |
| `make clean` | Runs `make stop`, removes the active mission build tree, and cleans the 42 and GSW images | Retains Yamcs archives and legacy GSW volumes, removes transient Simulith volumes | Also prunes dangling images through the 42 cleanup path |
| `make clean-cache` | Retains source and the generated build tree while removing run-specific pinned GSW image tags | Deletes labeled SHIRE run archives containing telemetry, metadata, and bookmarks, keeps unlabeled legacy GSW volumes, and attempts to remove `simulith_ipc` | Refuses active archive mounts before deleting any run and prunes unused Docker builder cache |
| `make uninstall` | Removes `build/`, `.container.stamp`, and Docker containers and images matching SHIRE names | Deletes labeled SHIRE run archives through `clean-cache`, keeps unlabeled legacy GSW volumes, and removes transient Simulith volumes | Removes matching SHIRE networks after running the broader clean and cache actions |

`make clean-cache` identifies SHIRE replay databases by their run-ID volume names and `shire.archive=true` label.
It first refuses cleanup if any such archive is mounted by a running container.
Stop the live stack or replay server before running it.
It removes stopped containers still attached to those archives, then the archive volumes and run-specific image tags.
It does not guess at or delete older unlabeled `gsw-data` volumes or mission-scoped transient Compose volumes.
The artifact and volume removal inside `make clean` is conditional on the configured build image existing locally.

To stop the default DRM and remove its transient IPC volume, use:

```bash
docker compose -f build/drm/shire-compose.yaml down --volumes --remove-orphans
```

The separately allocated external Yamcs archive is retained by `make stop` and `make clean`.
List archives with `make replay-list`, remove one with `make replay-delete RUN=<run-id>`, or remove all labeled SHIRE runs with `make clean-cache`.
Capture container logs and test evidence before cleanup removes their source containers.

## Monte Carlo campaign trials

`make campaign CAMPAIGN=<name>` runs many trials of one scenario concurrently, bounded by `MAX_PARALLEL`.
Each trial suffixes every container, network, and transient volume name from the generated Compose file with its own instance token, for example `shire-fsw-sat-1-0007` instead of `shire-fsw-sat-1`.
Each trial publishes a Yamcs host port offset from 8090 by a stride the campaign runner assigns.
This is what lets concurrent trials for the same mission and spacecraft coexist without the collision the DRM and CLI environments would otherwise hit.

Every trial's containers, networks, and transient volumes also carry a `shire.instance` Docker label.
Find and remove a specific trial's resources directly:

```bash
docker ps -aq --filter label=shire.instance=<token> | xargs -r docker rm -f
docker network ls -q --filter label=shire.instance=<token> | xargs -r docker network rm
docker volume ls -q --filter label=shire.instance=<token> | xargs -r docker volume rm
```

Omit `=<token>` on any of the three filters above to match every instance-labeled resource regardless of token, the same sweep `tools/shire-campaign.py` itself runs unconditionally at the start of every campaign, to clear a prior crashed run's orphans before it begins.
A campaign run also performs this sweep, scoped to only its own trials, on `SIGINT`/`SIGTERM`.
See [Monte Carlo campaigns](monte-carlo-campaigns.md) for the full campaign mechanism.

## Common build patterns

* `make cfg` runs the Python orchestrator inside the build image.
* C/C++ and cFS builds run in the build image with the repository mounted.
* Director, Server, FSW, 42, YAMCS, CryptoLib, and CLI Dockerfiles package runtime artifacts into separate images.
* `make` invokes the configured simulation, FSW, and GSW build sequence.

## Resource notes

The compose template applies CPU and memory limits to services.
These are resource ceilings, not guarantees, and the combined stack still requires a capable host.
Check `docker stats` when the simulation cannot maintain the requested rate.

## Network exposure

The generated Compose files use a bridge network named from the selected spacecraft.
Docker service names provide discovery between containers on that network.

| Interface | Current exposure | Purpose |
| --- | --- | --- |
| Host TCP 8090 | Published by the DRM as `8090:8090`, shifted by a campaign trial's port offset | Browser and API access to YAMCS |
| Internal UDP 1234 and 1235 | Not published by Compose | Direct command and telemetry between YAMCS and FSW |
| Internal UDP 12343 through 12346 | Not published by Compose | Radio and CryptoLib command and telemetry path |
| Internal UDP 50042, 50044, and 50060 | Not published by Compose | Director truth and visualization telemetry plus simulator backdoor commanding |
| Internal UDP 50043 and 50061 | Not published by Compose | Server status telemetry into YAMCS and Server backdoor commanding from YAMCS |
| Shared `/tmp` volume | Not a network interface | ZeroMQ IPC and 42 socket exchange among participating services |

The short port mapping for 8090 binds through Docker on host interfaces rather than restricting access to localhost.
Host firewall rules and Docker daemon configuration can affect reachability, but the checked in Compose templates do not request a loopback only bind.

The UDP links are intended for communication inside the Compose bridge and are not listed under `ports`.
Do not rely on the bridge network alone as a security boundary because any connected container can attempt to reach those listeners.

For a workstation that can receive untrusted network traffic, consider changing the generated template mappings to `127.0.0.1:8090:8090`.
Make that change to the `ports` entry of the `shire-gsw` service in `cfg/shire-compose.j2`, then run `make cfg` rather than editing generated Compose files.
`cfg/cli-compose.j2` has no 8090 mapping, so editing it changes nothing for this port.

The runtime is a development environment and not production grade.
It publishes browser interfaces, uses internal UDP services, shares a Docker network and IPC volume, and includes YAMCS defaults intended for development.
Do not expose it to an untrusted network without reviewing credentials, secrets, ports, privileges, volumes, and application level authentication.

***
Last reviewed: 20261027
