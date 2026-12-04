# SHIRE

[![CI](https://github.com/VoyagerTechnologies-Public/shire/actions/workflows/ci.yml/badge.svg?branch=dev)](https://github.com/VoyagerTechnologies-Public/shire/actions/workflows/ci.yml?query=branch%3Adev)
[![Documentation](https://github.com/VoyagerTechnologies-Public/shire/actions/workflows/docs.yml/badge.svg?branch=dev)](https://github.com/VoyagerTechnologies-Public/shire/actions/workflows/docs.yml?query=branch%3Adev)
[![Codecov](https://codecov.io/gh/VoyagerTechnologies-Public/shire/branch/dev/graph/badge.svg)](https://codecov.io/gh/VoyagerTechnologies-Public/shire)

The Software & Hardware Integration Runtime Environment (SHIRE) is an open source simulation environment that emulates satellite flight hardware and interfaces in software.
It lets teams develop, integrate, and test a complete mission from day one.

Voyager-authored SHIRE material is released under the repository's permissive
open source license. Included third-party material remains under its own terms.
SHIRE follows [Semantic Versioning](https://semver.org/).
See [CHANGELOG.md](CHANGELOG.md) for release history.

## Licensing and third-party software

SHIRE is a multi-license distribution. The root [LICENSE](LICENSE) applies only
to Voyager-authored SHIRE material and does not replace the licenses or notices
shipped with submodules, vendored source, dependencies, or data assets. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for path-level license and
provenance boundaries and [SBOM.md](SBOM.md) for the source and dependency
inventory. A recursive checkout and every release package must retain all
applicable upstream license and notice files.

## Quick Start

Use a supported Linux environment or Windows 11 with WSL 2 and install these prerequisites:

* Docker Engine and Compose
* Make
* Git
* Python 3 with PyYAML (`python3 -c "import yaml"`)

No registry login or access token is needed: the container images are public.
See [Docker and Containers](atlas/docs/manual/how-to/docker.md) for forks and mirrors.

Once they are installed, you can:

* Clone
  * `git clone --recurse-submodules https://github.com/VoyagerTechnologies-Public/shire.git`
  * `cd shire`
* Build
  * `make`
* Run
  * `make start`
* Use
  * Open GSW
    * `firefox localhost:8090`
  * Open the live Earth-orbit visualization
    * `firefox localhost:8090/visualization/`
  * Attach to containers to pause / play time
    * `docker attach shire-server-drm`
* Replay a retained run
  * `make replay-list`
  * `make replay RUN=<run-id>`
  * `make replay-delete RUN=<run-id>` removes one archive; `make clean-cache` deletes all labeled SHIRE replay archives.
* Stop
  * CTRL+C
  * Inspect volumes and logs as desired
  * `make stop`
* Automate
  * Confirm one scenario completes cleanly, no GUI: `make scenario SCENARIO=<name>`
  * Run many trials of a scenario against varied initial conditions and aggregate the results: `make campaign CAMPAIGN=<name>`
  * See [Scenarios and initial conditions](atlas/docs/manual/how-to/scenarios.md) and [Monte Carlo campaigns](atlas/docs/manual/how-to/monte-carlo-campaigns.md)

## Documentation

The [SHIRE Atlas](https://voyagertechnologies-public.github.io/shire/) is the published project documentation.
Its source is maintained as a self contained project in [atlas](atlas) and configured by [atlas/zensical.toml](atlas/zensical.toml).
To preview it locally:

```sh
cd atlas
python3 -m pip install --requirement requirements.txt
python3 -m zensical serve
```

From the repository root, run `make docs-check` to validate documentation style, links, assets, commands, procedures, selected repository facts, and the production build.
From `./atlas`, run `python3 -m zensical build --clean --strict` to verify the documentation before submitting a change.

## Project Status

See the repository activity, releases, and [CHANGELOG.md](CHANGELOG.md) for the current project status.
If the project is archived, its status will be shown on GitHub and noted here.

## Software Bill of Materials (SBOM)

A source level inventory of system components, declared third party dependencies, container images, build tooling, and known coverage gaps is in [SBOM.md](SBOM.md).
The machine readable SBOM is available as [sbom.cdx.json](sbom.cdx.json) in CycloneDX 1.6 JSON format.

## Disclaimer

THE SOFTWARE IS PROVIDED "AS IS," "WITH ALL FAULTS," AND WITHOUT WARRANTY OF ANY KIND.
TO THE MAXIMUM EXTENT PERMITTED BY APPLICABLE LAW, THE COPYRIGHT HOLDERS, AUTHORS, MAINTAINERS, AND CONTRIBUTORS DISCLAIM ALL WARRANTIES, WHETHER EXPRESS, IMPLIED, STATUTORY, OR OTHERWISE, INCLUDING BUT NOT LIMITED TO WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, TITLE, NON-INFRINGEMENT, SECURITY, RELIABILITY, ACCURACY, AVAILABILITY, QUIET ENJOYMENT, AND ANY WARRANTIES ARISING OUT OF COURSE OF DEALING, COURSE OF PERFORMANCE, OR USAGE OF TRADE.
NO COPYRIGHT HOLDER, AUTHOR, MAINTAINER, OR CONTRIBUTOR WARRANTS THAT THE SOFTWARE WILL OPERATE WITHOUT INTERRUPTION, BE ERROR-FREE, BE SECURE, MEET YOUR REQUIREMENTS, OR BE FREE FROM DEFECTS, VULNERABILITIES, MALICIOUS CODE, DATA LOSS, OR OTHER HARMFUL COMPONENTS.

See [LICENSE](LICENSE) for the full terms.
