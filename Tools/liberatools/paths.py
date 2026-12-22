"""Where test data that outlives one run is kept on this machine."""
import tempfile
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
SKIP_ALLOWLIST = 'Tools/test-skip-allowlist.json'
WORKSPACE = Path('G:/libera_agent_test_work_space')   # the test machine's workspace; absent elsewhere
# Where the engines are when local-test-paths.json does not say it.
ENGINE_ROOTS = {'unreal_engine_root': 'C:/Program Files/Epic Games/UE_5.9', 'unreal58_engine_root': 'C:/Program Files/Epic Games/UE_5.8'}


def workspace_or_temp(in_workspace: str, in_temp: str) -> Path:
    """A folder of the test workspace, or one in the temp folder on a machine without the workspace."""
    return WORKSPACE / in_workspace if WORKSPACE.is_dir() else Path(tempfile.gettempdir()) / in_temp


def scratch_root() -> Path:
    """Where tests put their own throw-away folders."""
    return WORKSPACE if WORKSPACE.is_dir() else Path(tempfile.gettempdir())
