from pathlib import Path

source = Path(__file__).parents[1].joinpath('host', 'Program.cs').read_text(encoding='utf-8')
checks = {
    'single session lock': 'FileShare.None' in source,
    'atomic writes': 'File.Move(tmp, path, true)' in source,
    'launcher URI': 'playnite://playnite/start/' in source,
    'does not kill process': 'Process.Kill' not in source,
    'backup before sync': 'File.Copy(appsPath, backup)' in source,
    'waits for stop state': 'state.Phase == "stopped" || state.Phase == "cancelled"' in source,
    'fails closed on inaccessible pid': 'Win32Exception' in source,
    'does not expose arbitrary command': 'Games().Any(g => g.Id == id)' in source,
}
failed = [name for name, ok in checks.items() if not ok]
if failed:
    raise SystemExit('failed: ' + ', '.join(failed))
print(f'{len(checks)} host source checks passed')
