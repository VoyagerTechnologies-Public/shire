# Makefile for SHIRE development
.PHONY: 42 board-build board-connect board-deploy board-inspect board-prepare board-scenario board-start board-stop board-test build build-complexity campaign cfg cfg-cli cfg-compose-only clean clean-42 clean-cache clean-cli clean-fsw clean-gsw clean-sim cli cli-start complexity container container-export container-import container-use-local debug docs-check docs-serve fsw gsw help list mold perf perf-compare perf-smoke replay replay-delete replay-list scenario scenario-smoke screenshots screenshots-check screenshots-setup sim start stop test-fsw test-sim test-simulith uninstall
.DEFAULT_GOAL := build

# Build image name
export BUILD_IMAGE ?= ghcr.io/voyagertechnologies-public/shire-base:0.0.1
NATIVE_RUNTIME_IMAGE := ghcr.io/voyagertechnologies-public/shire-native-runtime:0.0.1
VIEWER_BASE_IMAGE := ghcr.io/voyagertechnologies-public/shire-viewer-base:0.0.1
YAMCS_BUILD_IMAGE := ghcr.io/voyagertechnologies-public/shire-yamcs:0.0.1
YAMCS_RUNTIME_IMAGE := ghcr.io/voyagertechnologies-public/shire-yamcs-runtime:0.0.1
OFFLINE_IMAGES := $(BUILD_IMAGE) $(NATIVE_RUNTIME_IMAGE) $(VIEWER_BASE_IMAGE) $(YAMCS_BUILD_IMAGE) $(YAMCS_RUNTIME_IMAGE)

# Common paths
TOOLS_DIR := $(CURDIR)/tools

# Read spacecraft, mission, fsw, and gsw from active.yaml for unified build directory structure
BUILD_DIR := $(CURDIR)/build
SPACECRAFT := $(shell grep '^spacecraft:' $(BUILD_DIR)/active.yaml 2>/dev/null | sed 's/spacecraft: *//' | tr -d ' ')
MISSION := $(shell grep '^mission:' $(BUILD_DIR)/active.yaml 2>/dev/null | sed 's/mission: *//' | tr -d ' ')
FSW_DIR := $(shell grep '^fsw_dir:' $(BUILD_DIR)/active.yaml 2>/dev/null | sed 's/fsw_dir: *//' | tr -d ' ')
GSW_DIR := $(shell grep '^gsw_dir:' $(BUILD_DIR)/active.yaml 2>/dev/null | sed 's/gsw_dir: *//' | tr -d ' ')
FSW_DIR := $(if $(FSW_DIR),$(FSW_DIR),cfs)
GSW_DIR := $(if $(GSW_DIR),$(GSW_DIR),yamcs)
export FSW_DIR GSW_DIR
ifneq ($(SPACECRAFT),)
ifneq ($(MISSION),)
export BUILDDIR_MISSION := $(BUILD_DIR)/$(MISSION)/
export BUILDDIR_BASE := $(BUILDDIR_MISSION)/$(SPACECRAFT)
export BUILDDIR_SIM := $(BUILDDIR_BASE)/sim
export BUILDDIR_FSW := $(BUILDDIR_BASE)/fsw
export BUILDDIR_GSW := $(BUILDDIR_BASE)/gsw
export BUILDDIR_COMP := $(BUILDDIR_BASE)/comp
endif
endif

# Leave an omitted BOARD to the launcher, which reads build/active.yaml.
BOARD ?=
BOARD_PROFILE_ARG = $(if $(strip $(BOARD)),--profile "$(BOARD)")
BOARD_ARGS ?=

# Commands
42: cfg
	python3 tools/shire-build.py 42

board-build:
	python3 tools/shire-board.py build $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-connect:
	python3 tools/shire-board.py connect $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-deploy:
	python3 tools/shire-board.py deploy $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-inspect:
	python3 tools/shire-board.py inspect $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-prepare:
	python3 tools/shire-board.py prepare $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-scenario:
	python3 tools/shire-board.py scenario $(BOARD_PROFILE_ARG) --scenario "$(SCENARIO)" $(BOARD_ARGS)

board-start:
	python3 tools/shire-board.py start $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-stop:
	python3 tools/shire-board.py stop $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

board-test:
	python3 tools/shire-board.py test $(BOARD_PROFILE_ARG) $(BOARD_ARGS)

build: cfg
	python3 tools/shire-build.py build

build-complexity:
	./tools/complexity-report.sh build/coverage-complexity.txt

campaign:
	@if [ -z "$(CAMPAIGN)" ]; then \
		echo "CAMPAIGN=<name> is required. Available campaigns:"; \
		python3 tools/shire-campaign.py --list-campaigns; \
		exit 2; \
	fi
	python3 tools/shire-campaign.py --campaign "$(CAMPAIGN)" $(if $(MAX_PARALLEL),--max-parallel "$(MAX_PARALLEL)",)

cfg: container
	docker run --rm --network none -v $(CURDIR):$(CURDIR) -w $(CURDIR)/tools --user $(shell id -u):$(shell id -g) $(BUILD_IMAGE) python3 shire-orchestrator.py

cfg-cli: container
	docker run --rm --network none -v $(CURDIR):$(CURDIR) -w $(CURDIR)/tools --user $(shell id -u):$(shell id -g) $(BUILD_IMAGE) python3 shire-orchestrator.py --cli-debug

cfg-compose-only: container
	docker run --rm --network none -v $(CURDIR):$(CURDIR) -w $(CURDIR)/tools --user $(shell id -u):$(shell id -g) $(BUILD_IMAGE) python3 shire-orchestrator.py --compose-only

clean:
	$(MAKE) stop
	$(MAKE) clean-fsw
	rm -rf $(BUILD_DIR)/sim-coverage
	@if docker image inspect $(BUILD_IMAGE) >/dev/null 2>&1; then \
		$(MAKE) clean-42; \
		rm -rf $(BUILDDIR_MISSION); \
		$(MAKE) clean-gsw; \
		docker volume ls -q --filter "name=simulith_ipc" | xargs -r docker volume rm; \
	else \
		echo "Docker image $(BUILD_IMAGE) does not exist. Skipping clean subcommands."; \
	fi

clean-42:
	python3 tools/shire-build.py clean-42

clean-cache:
	python3 tools/shire-archives.py purge
	docker builder prune -f
	docker volume rm -f simulith_ipc || true

clean-cli:
	python3 tools/shire-build.py clean-cli

clean-fsw:
	cd $(FSW_DIR) && $(MAKE) clean

clean-gsw:
	cd $(GSW_DIR) && $(MAKE) clean

clean-sim:
	python3 tools/shire-build.py clean-sim

cli: cfg-cli
	python3 tools/shire-build.py cli

cli-start: cfg
	docker compose -f $(BUILDDIR_MISSION)/cli-compose.yaml up

complexity: container
	docker run --rm -v $(CURDIR):$(CURDIR) -w $(CURDIR) --user $(shell id -u):$(shell id -g) $(BUILD_IMAGE) make build-complexity

container: .container.stamp
	@for image in $(OFFLINE_IMAGES); do \
		docker image inspect "$$image" >/dev/null || { echo "Missing dependency image $$image; run make -B container while online"; exit 1; }; \
	done

.container.stamp: tools/Dockerfile.base tools/requirements.txt tools/Dockerfile.native-runtime \
                yamcs/Dockerfile.viewer-base yamcs/Dockerfile.yamcs yamcs/Dockerfile.runtime-base \
                yamcs/pom.xml yamcs/visualization/package.json yamcs/visualization/package-lock.json
	@command -v docker >/dev/null 2>&1 || { echo "Error: docker is not installed or not in PATH."; exit 1; }
	@docker build -t $(BUILD_IMAGE) -f tools/Dockerfile.base \
		--build-arg USER_ID=$(shell id -u) --build-arg GROUP_ID=$(shell id -g) tools
	@docker build -t $(NATIVE_RUNTIME_IMAGE) -f tools/Dockerfile.native-runtime tools
	@docker build -t $(VIEWER_BASE_IMAGE) -f yamcs/Dockerfile.viewer-base yamcs
	@docker build -t $(YAMCS_BUILD_IMAGE) -f yamcs/Dockerfile.yamcs yamcs
	@docker build -t $(YAMCS_RUNTIME_IMAGE) -f yamcs/Dockerfile.runtime-base yamcs
	@touch .container.stamp

# Use an image bundle on a disconnected host without re-running package installs.
container-use-local:
	@for image in $(OFFLINE_IMAGES); do \
		docker image inspect "$$image" >/dev/null || { echo "Missing dependency image $$image"; exit 1; }; \
	done
	@docker run --rm --network none -v $(CURDIR)/tools/requirements.txt:/local/requirements.txt:ro $(BUILD_IMAGE) \
		sh -c 'cmp /requirements.txt /local/requirements.txt && python3 -c "import yaml, jinja2"'
	@docker run --rm --network none $(NATIVE_RUNTIME_IMAGE) sh -c 'dpkg-query -W libzmq5 libgcrypt20 >/dev/null'
	@docker run --rm --network none -v $(CURDIR)/yamcs/visualization:/local:ro $(VIEWER_BASE_IMAGE) \
		sh -c 'cmp /baseline/package.json /local/package.json && cmp /baseline/package-lock.json /local/package-lock.json'
	@docker run --rm --network none -v $(CURDIR)/yamcs/pom.xml:/local/pom.xml:ro $(YAMCS_BUILD_IMAGE) \
		cmp /baseline-pom.xml /local/pom.xml
	@docker run --rm --network none $(YAMCS_RUNTIME_IMAGE) sh -c 'curl --version >/dev/null && python3 -c "import requests"'
	@touch .container.stamp

container-export: container
	@test -n "$(FILE)" || { echo "FILE=<bundle.tar> is required"; exit 2; }
	docker image save -o "$(FILE)" $(OFFLINE_IMAGES)

container-import:
	@test -n "$(FILE)" || { echo "FILE=<bundle.tar> is required"; exit 2; }
	docker image load -i "$(FILE)"
	@$(MAKE) container-use-local

debug: cfg
	docker run --rm -it -v $(CURDIR):$(CURDIR) --name "shire_fsw_debug" -w $(CURDIR) --user $(shell id -u):$(shell id -g) --sysctl fs.mqueue.msg_max=10000 --ulimit rtprio=99 --cap-add=sys_nice $(BUILD_IMAGE) /bin/bash

docs-check:
	python3 atlas/scripts/check_docs.py
	cd atlas && python3 -m zensical build --clean --strict

docs-serve:
	cd atlas && python3 -m zensical serve

fsw: cfg
	python3 tools/shire-build.py fsw

gsw: cfg
	python3 tools/shire-build.py gsw

help:
	@echo "Usage: make <target>"
	@echo "Targets:"
	@echo "  42             - Build 42 simulator container"
	@echo "  board-build    - Build BOARD=<profile> host simulators/ground services and the selected target cFS bundle"
	@echo "  board-connect  - Establish board SSH or open a running QEMU guest shell"
	@echo "  board-deploy   - Upload the board runtime or package the QEMU guest image and Compose"
	@echo "  board-inspect  - Inspect board Linux or local QEMU platform/bundle artifacts"
	@echo "  board-prepare  - Build the QEMU platform or configured board SDK/userspace; otherwise check supplied inputs"
	@echo "  board-scenario - Run SCENARIO=<name> with BOARD=<profile> cFS and host simulators/Yamcs"
	@echo "  board-start    - Start physical or emulated cFS with host simulators and Yamcs"
	@echo "  board-stop     - Stop the selected processor PIL lab, preserving logs and archives"
	@echo "  board-test     - Run repeated processor PIL acceptance with the selected profile"
	@echo "  build          - Build the full runtime environment"
	@echo "  campaign       - Run CAMPAIGN=<name> Monte Carlo trials and aggregate results (optional MAX_PARALLEL=N)"
	@echo "  cfg            - Run orchestrator to configure environment"
	@echo "  cfg-cli        - Enable debug for the selected CLI component and configure its environment"
	@echo "  cli            - Build CLI components"
	@echo "  cli-start      - Start CLI compose"
	@echo "  clean          - Remove build artifacts and stop compose"
	@echo "  clean-42       - Clean 42 simulator container"
	@echo "  clean-cache    - Delete retained SHIRE replay archives and prune Docker build cache"
	@echo "  clean-cli      - Clean CLI components"
	@echo "  clean-fsw      - Clean FSW components"
	@echo "  clean-gsw      - Clean GSW components"
	@echo "  clean-sim      - Clean simulation components"
	@echo "  complexity     - Generate the cyclomatic complexity report"
	@echo "  container      - Build the Docker container"
	@echo "  debug          - Start a debug shell in the container"
	@echo "  docs-check     - Validate and build the Atlas"
	@echo "  docs-serve     - Preview the Atlas locally"
	@echo "  fsw            - Build FSW (includes Docker image)"
	@echo "  gsw            - Build GSW (includes Docker image)"
	@echo "  list           - List enabled components from configuration"
	@echo "  mold           - Create new component from demo template (Usage: make mold COMP=<name>)"
	@echo "  perf           - Run full-output reference, 1x/25x/50x fidelity, and three >50x trials"
	@echo "  perf-compare   - Run perf and compare with BASELINE=<report.json>"
	@echo "  perf-smoke     - Build and run one short synchronized diagnostic trial"
	@echo "  replay-list    - List retained Yamcs run archives"
	@echo "  replay         - Serve RUN=<run-id> from its native Yamcs archive"
	@echo "  replay-delete  - Explicitly remove RUN=<run-id> archive"
	@echo "  scenario       - Run SCENARIO=<name> headlessly and confirm a clean pass (no GUI)"
	@echo "  scenario-smoke - Run the active scenario + IC twice and confirm exact repeat"
	@echo "  screenshots    - Capture SCENARIO=<name> documentation screenshots (optional ONLY=<shot>, ATTACH=1)"
	@echo "  screenshots-check - Confirm SCENARIO=<name> screenshots match the scenario page"
	@echo "  screenshots-setup - Install Playwright and headless Chromium under build/"
	@echo "  sim            - Build Simulith and component simulators (includes Docker images)"
	@echo "  start          - Start lab compose"
	@echo "  stop           - Stop lab and CLI compose, clean up Docker images"
	@echo "  test-fsw       - Build and run cFS FSW unit/coverage tests (CTEST_JOBS=N runs the tests in parallel)"
	@echo "  test-sim       - Build and run component-simulator tests"
	@echo "  test-simulith  - Build and run Simulith core tests"
	@echo "  uninstall      - Remove containers, images, volumes, and networks"
	@echo ""
	@echo "Board selection: BOARD=<profile> selects and saves build/active.yaml board (fallback: qemu-zynq)."
	@echo "Board profiles: qemu-zynq, zybo7020, rpi5, or a profile YAML path."
	@echo "Board options: BOARD_ARGS=\"<launcher options>\" (emulator profile: qemu-zynq)."

list: cfg
	python3 tools/shire-build.py list

mold:
	@if [ "$(COMP)" = "" ]; then \
		echo "Error: COMP parameter is required"; \
		echo "Usage: make mold COMP=<name>"; \
		echo "Example: make mold COMP=my_sensor"; \
		exit 1; \
	fi
	python3 $(TOOLS_DIR)/shire-comp-mold.py "$(COMP)"

perf: build
	python3 tools/shire-perf.py --mode perf

perf-compare: build
	@if [ -z "$(BASELINE)" ]; then echo "BASELINE=<report.json> is required"; exit 2; fi
	python3 tools/shire-perf.py --mode compare --baseline "$(BASELINE)"

perf-smoke: build
	python3 tools/shire-perf.py --mode smoke

scenario:
	@if [ -z "$(SCENARIO)" ]; then \
		echo "SCENARIO=<name> is required. Available scenarios:"; \
		python3 tools/shire-scenario.py --list-scenarios; \
		exit 2; \
	fi
	python3 tools/shire-scenario.py --scenario "$(SCENARIO)"

scenario-smoke: build
	python3 tools/shire-perf.py --mode determinism

screenshots-setup:
	python3 tools/shire-screenshots.py setup

screenshots-check:
	@test -n "$(SCENARIO)" || { echo "SCENARIO=<name> is required"; exit 2; }
	python3 tools/shire-screenshots.py check --scenario "$(SCENARIO)"

screenshots:
	@test -n "$(SCENARIO)" || { echo "SCENARIO=<name> is required"; exit 2; }
	@test -x "$(BUILD_DIR)/screenshots-venv/bin/python" || { echo "Run make screenshots-setup first"; exit 2; }
	$(BUILD_DIR)/screenshots-venv/bin/python tools/shire-screenshots.py run --scenario "$(SCENARIO)" \
		$(if $(ONLY),--only $(ONLY)) $(if $(ATTACH),--attach)

sim: cfg
	python3 tools/shire-build.py sim

start:
	python3 tools/shire-archives.py start --mission $(MISSION) --spacecraft $(SPACECRAFT) --scenario manual --image shire-gsw-$(MISSION):$(SPACECRAFT) --compose $(BUILDDIR_MISSION)/shire-compose.yaml

replay-list:
	python3 tools/shire-archives.py list

replay:
	@test -n "$(RUN)" || { echo "RUN=<run-id> is required"; exit 2; }
	python3 tools/shire-archives.py replay $(RUN) --port $(if $(PORT),$(PORT),8090)

replay-delete:
	@test -n "$(RUN)" || { echo "RUN=<run-id> is required"; exit 2; }
	python3 tools/shire-archives.py delete $(RUN)

stop:
	@if [ -f "$(BUILDDIR_MISSION)/cli-compose.yaml" ]; then \
		docker compose -f "$(BUILDDIR_MISSION)/cli-compose.yaml" down --remove-orphans -v; \
	else \
		echo "Skipping missing compose file: $(BUILDDIR_MISSION)/cli-compose.yaml"; \
	fi
	@if [ -f "$(BUILDDIR_MISSION)/shire-compose.yaml" ]; then \
		docker compose -f "$(BUILDDIR_MISSION)/shire-compose.yaml" down --remove-orphans -v; \
	else \
		echo "Skipping missing compose file: $(BUILDDIR_MISSION)/shire-compose.yaml"; \
	fi
	@echo ""
	@echo "To cleanup Docker build cache, run: make clean-cache"

# Compile and process coverage with every CPU but one, as CI and the component Makefiles do. The tests themselves
# stay sequential unless CTEST_JOBS=<n> is given: two OSAL tests wait on real time for 30 s each, so a parallel run
# is about 40 s shorter, but the sequential order is the one the suite has always been validated in.
TEST_FSW_JOBS := $(shell n=$$(nproc 2>/dev/null || echo 1); if [ $$n -le 1 ]; then echo 1; else expr $$n - 1; fi)

# The tests support the nominal configuration only: with debug on, the application unit tests reach debug code that
# their stubs do not model. So this renders the nominal scenario for its own run, whatever scenario was run last, and
# leaves build/active.yaml alone. Every target that uses the generated files runs cfg first, which configures the
# active scenario again.
test-fsw: clean-fsw container
	docker run --rm --network none -v $(CURDIR):$(CURDIR) -w $(CURDIR)/tools --user $(shell id -u):$(shell id -g) $(BUILD_IMAGE) python3 shire-orchestrator.py --scenario nominal
	docker run --rm -v $(CURDIR):$(CURDIR) --user $(shell id -u):$(shell id -g) --sysctl fs.mqueue.msg_max=10000 --ulimit rtprio=99 --cap-add=sys_nice -e SHIRE_COVERAGE_JOBS=$(TEST_FSW_JOBS) $(if $(CTEST_JOBS),-e CTEST_PARALLEL_LEVEL=$(CTEST_JOBS)) -w $(CURDIR)/$(FSW_DIR) $(BUILD_IMAGE) make -j$(TEST_FSW_JOBS) build-test

test-sim: clean-sim container
	docker run --rm -v $(CURDIR):$(CURDIR) --user $(shell id -u):$(shell id -g) -w $(CURDIR)/simulith $(BUILD_IMAGE) make build-comp-test

test-simulith: container
	docker run --rm -v $(CURDIR):$(CURDIR) --user $(shell id -u):$(shell id -g) -w $(CURDIR)/simulith $(BUILD_IMAGE) make clean build-test

uninstall: clean clean-cache
	rm -rf $(BUILD_DIR) .container.stamp
	docker ps -a --filter "name=shire-" -q | xargs -r docker rm -f
	@docker images --format '{{.Repository}}:{{.Tag}}' | \
		awk '/^shire-/ && !/^shire-gsw-archive:/ && !/:<none>$$/ {print}' | \
		xargs -r docker rmi
	docker volume ls -q --filter "name=simulith_ipc" | xargs -r docker volume rm
	docker network ls -q --filter "name=shire-net" | xargs -r docker network rm
	docker network ls -q --filter "name=cfg_shire-net" | xargs -r docker network rm
	@echo ""
	@echo ""
