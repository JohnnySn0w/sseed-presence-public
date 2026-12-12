import json
import os
import pathlib
import re
import textwrap
import unittest


REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
DEFAULT_WORKFLOW = REPO_ROOT / ".github" / "workflows" / "esp32-p0.yml"
DEFAULT_TOOLCHAIN = REPO_ROOT / "tools" / "esp32" / "toolchain.json"
CHECKOUT_ACTION = "actions/checkout@11d5960a326750d5838078e36cf38b85af677262"
UPLOAD_ACTION = "actions/upload-artifact@ea165f8d65b6e75b540449e92b4886f43607fa02"
SELF_TEST_COMMAND = "python3 tools/esp32/test_muse_ci_disk_contract.py -v"
MUSE_BUILD_COMMAND = "./tools/esp32/build-muse.ps1 -MusePath ./scratch/muse-sdk"
IDF_IMAGE = (
    "espressif/idf:v6.0.1@"
    "sha256:efc19fae2f52fc6873630c668da26aa834139a063b5fb73a46ebc0dbd217b587"
)
EXPECTED_CLEANUP_SCRIPT = textwrap.dedent(
    """\
    set -euo pipefail
    root_free_kib_before="$(df --output=avail -k / | awk 'NR == 2 { print $1 }')"
    if ! [[ "$root_free_kib_before" =~ ^[0-9]+$ ]]; then
      echo "invalid root free KiB before: $root_free_kib_before" >&2
      exit 1
    fi
    printf 'root-free-kib-before=%s\\n' "$root_free_kib_before"

    cleanup_targets=(
      /usr/local/lib/android
      /opt/ghc
    )
    for target in "${cleanup_targets[@]}"; do
      if [[ -e "$target" ]]; then
        sudo du -sh -- "$target"
        sudo rm -rf --one-file-system --preserve-root=all -- "$target"
      fi
    done

    root_free_kib_after="$(df --output=avail -k / | awk 'NR == 2 { print $1 }')"
    if ! [[ "$root_free_kib_after" =~ ^[0-9]+$ ]]; then
      echo "invalid root free KiB after: $root_free_kib_after" >&2
      exit 1
    fi
    root_free_kib_reclaimed=$((root_free_kib_after - root_free_kib_before))
    if (( root_free_kib_reclaimed < 0 )); then
      echo "root free KiB reclaimed is negative: $root_free_kib_reclaimed" >&2
      exit 1
    fi
    if ! [[ "$root_free_kib_reclaimed" =~ ^[0-9]+$ ]]; then
      echo "invalid root free KiB reclaimed: $root_free_kib_reclaimed" >&2
      exit 1
    fi
    printf 'root-free-kib-after=%s\\n' "$root_free_kib_after"
    printf 'root-free-kib-reclaimed=%s\\n' "$root_free_kib_reclaimed"
    """
).strip()
EXPECTED_SELF_TEST_STEP = textwrap.dedent(
    f"""\
    - name: Validate Muse CI disk contract
      shell: bash
      run: {SELF_TEST_COMMAND}
    """
).strip()
EXPECTED_CLEANUP_STEP = (
    "- name: Reclaim runner disk for Muse build\n"
    "  shell: bash\n"
    "  run: |\n"
    + textwrap.indent(EXPECTED_CLEANUP_SCRIPT, "    ")
)
EXPECTED_P0_CLEANUP_STEP = EXPECTED_CLEANUP_STEP.replace(
    "Reclaim runner disk for Muse build", "Reclaim runner disk for P0 build", 1
)
P0_BUILD_COMMAND = "./tools/esp32/build.ps1 build"


def workflow_path():
    return pathlib.Path(os.environ.get("MUSE_CI_WORKFLOW", DEFAULT_WORKFLOW))


def toolchain_path():
    return pathlib.Path(os.environ.get("MUSE_CI_TOOLCHAIN", DEFAULT_TOOLCHAIN))


def job_text(workflow, job_name):
    marker = f"  {job_name}:\n"
    start = workflow.find(marker)
    if start < 0:
        raise AssertionError(f"workflow is missing job {job_name!r}")
    body_start = start + len(marker)
    next_job = re.search(r"(?m)^  [A-Za-z0-9_-]+:\s*$", workflow[body_start:])
    body_end = body_start + next_job.start() if next_job else len(workflow)
    return workflow[start:body_end]


def step_blocks(job):
    starts = [match.start() for match in re.finditer(r"(?m)^      - ", job)]
    return [
        job[start : starts[index + 1] if index + 1 < len(starts) else len(job)].rstrip()
        for index, start in enumerate(starts)
    ]


def unique_step(steps, needle):
    matches = [step for step in steps if needle in step]
    if len(matches) != 1:
        raise AssertionError(
            f"expected one Muse step containing {needle!r}; found {len(matches)}"
        )
    return matches[0]


def inline_run(step):
    match = re.search(r"(?m)^        run: (?!\|\s*$)(.+)$", step)
    if not match:
        raise AssertionError("step is missing an inline run command")
    return match.group(1).strip()


def block_run(step):
    match = re.search(r"(?m)^        run: \|\s*$", step)
    if not match:
        raise AssertionError("step is missing a block run command")
    return textwrap.dedent(step[match.end() :]).strip()


def normalized_step(step):
    return textwrap.dedent(step).strip()


class MuseCiDiskContractTests(unittest.TestCase):
    def setUp(self):
        self.workflow = workflow_path().read_text(encoding="utf-8")
        self.muse_job = job_text(self.workflow, "muse-185b")
        self.steps = step_blocks(self.muse_job)

    def test_muse_cleanup_is_bounded_measured_and_precedes_build(self):
        cleanup = unique_step(self.steps, "- name: Reclaim runner disk for Muse build")
        self_test = unique_step(self.steps, "- name: Validate Muse CI disk contract")
        sdk_checkout = unique_step(
            self.steps, "repository: facebookincubator/muse-gadget-sdk"
        )
        build = unique_step(
            self.steps, "- name: Build dedicated B overlay without service credentials"
        )

        lock_upload = unique_step(
            self.steps, "- name: Upload the resolved component lock"
        )

        self.assertEqual(len(self.steps), 7)
        self.assertLess(self.steps.index(sdk_checkout), self.steps.index(self_test))
        self.assertLess(self.steps.index(self_test), self.steps.index(cleanup))
        self.assertLess(self.steps.index(cleanup), self.steps.index(build))
        # T-7718: the drift-failure lock upload runs only on failure, after the build.
        self.assertLess(self.steps.index(build), self.steps.index(lock_upload))
        self.assertIn("        if: failure()", lock_upload)
        self.assertIn(f"        uses: {UPLOAD_ACTION}", lock_upload)
        self.assertIn(
            "          path: scratch/esp-build/muse-185b/build/dependencies.lock", lock_upload
        )
        self.assertEqual(normalized_step(self_test), EXPECTED_SELF_TEST_STEP)
        self.assertEqual(inline_run(self_test), SELF_TEST_COMMAND)
        self.assertEqual(normalized_step(cleanup), EXPECTED_CLEANUP_STEP)

        script = block_run(cleanup)
        targets = re.search(
            r"(?ms)^cleanup_targets=\(\n(?P<body>.*?)\n\)(?:\n|$)",
            script,
        )
        self.assertIsNotNone(targets)
        self.assertEqual(
            tuple(line.strip() for line in targets.group("body").splitlines()),
            ("/usr/local/lib/android", "/opt/ghc"),
        )
        self.assertEqual(script, EXPECTED_CLEANUP_SCRIPT)

        uses = re.findall(
            r"(?m)^      - uses: ([^ #\r\n]+)(?:\s+#.*)?$", self.muse_job
        )
        self.assertEqual(uses, [CHECKOUT_ACTION, CHECKOUT_ACTION, UPLOAD_ACTION])

    def test_muse_inputs_and_artifact_contract_remain_pinned(self):
        all_uses = re.findall(
            r"(?m)^\s+- uses: ([^ #\r\n]+)(?:\s+#.*)?$", self.workflow
        )
        checkout_uses = [use for use in all_uses if use.startswith("actions/checkout@")]
        self.assertEqual(checkout_uses, [CHECKOUT_ACTION] * 3)

        sdk_checkout = unique_step(
            self.steps, "repository: facebookincubator/muse-gadget-sdk"
        )
        self.assertIn(f"      - uses: {CHECKOUT_ACTION}", sdk_checkout)
        self.assertIn("          ref: 1b894f551e64416e2844452ec6056ec56d6a10f1", sdk_checkout)
        self.assertIn("          path: scratch/muse-sdk", sdk_checkout)
        self.assertIn("          persist-credentials: false", sdk_checkout)

        toolchain = json.loads(toolchain_path().read_text(encoding="utf-8"))
        self.assertEqual(toolchain, {"idf": "6.0.1", "image": IDF_IMAGE})

        build = unique_step(
            self.steps, "- name: Build dedicated B overlay without service credentials"
        )
        self.assertIn("        shell: pwsh", build)
        self.assertEqual(inline_run(build), MUSE_BUILD_COMMAND)

        upload = unique_step(self.steps, f"      - uses: {UPLOAD_ACTION}")
        self.assertIn("          name: muse-185b-${{ github.sha }}", upload)
        self.assertIn("          path: scratch/esp-build/muse-185b/package/", upload)
        self.assertIn("          if-no-files-found: error", upload)

    def test_p0_cleanup_matches_muse_and_precedes_build(self):
        # T-7358: the P0 job ran out of runner disk in xtensa-esp-elf-ar on
        # ubuntu-latest; it gets the same bounded, measured reclaim as Muse.
        p0_steps = step_blocks(job_text(self.workflow, "build"))
        cleanup = unique_step(p0_steps, "- name: Reclaim runner disk for P0 build")
        build = unique_step(p0_steps, "- name: Build and package with pinned ESP-IDF")
        checkout = p0_steps[0]

        self.assertEqual(len(p0_steps), 4)
        self.assertIn(f"      - uses: {CHECKOUT_ACTION}", checkout)
        self.assertLess(p0_steps.index(checkout), p0_steps.index(cleanup))
        self.assertLess(p0_steps.index(cleanup), p0_steps.index(build))
        self.assertEqual(normalized_step(cleanup), EXPECTED_P0_CLEANUP_STEP)
        self.assertEqual(block_run(cleanup), EXPECTED_CLEANUP_SCRIPT)
        self.assertIn("        shell: pwsh", build)
        self.assertEqual(inline_run(build), P0_BUILD_COMMAND)


if __name__ == "__main__":
    unittest.main()
