import * as path from "path";
import * as vscode from "vscode";
import { fileExists } from "../pathUtils";

export function deviceReferenceKey(filePath: string): string {
  const normalized = path.normalize(filePath);
  return process.platform === "win32" ? normalized.toLowerCase() : normalized;
}

/** Owns filesystem watchers and debounce timers for externally referenced devices. */
export class DeviceReferenceWatchers {
  private readonly watchers = new Map<string, vscode.FileSystemWatcher>();
  private readonly reloadTimers = new Map<string, NodeJS.Timeout>();

  constructor(private readonly onReload: (absolutePath: string) => void) {}

  reconcile(absolutePaths: Iterable<string>): void {
    const desired = new Map<string, string>();
    for (const absolutePath of absolutePaths) desired.set(deviceReferenceKey(absolutePath), absolutePath);
    for (const [key, watcher] of this.watchers) {
      if (desired.has(key)) continue;
      watcher.dispose();
      this.watchers.delete(key);
    }
    for (const [key, absolutePath] of desired) {
      if (this.watchers.has(key) || !fileExists(path.dirname(absolutePath))) continue;
      const watcher = vscode.workspace.createFileSystemWatcher(
        new vscode.RelativePattern(path.dirname(absolutePath), path.basename(absolutePath)),
      );
      const scheduleReload = () => this.scheduleReload(key, absolutePath);
      watcher.onDidChange(scheduleReload);
      watcher.onDidCreate(scheduleReload);
      watcher.onDidDelete(scheduleReload);
      this.watchers.set(key, watcher);
    }
  }

  dispose(): void {
    for (const timer of this.reloadTimers.values()) clearTimeout(timer);
    this.reloadTimers.clear();
    for (const watcher of this.watchers.values()) watcher.dispose();
    this.watchers.clear();
  }

  private scheduleReload(key: string, absolutePath: string): void {
    const previous = this.reloadTimers.get(key);
    if (previous) clearTimeout(previous);
    this.reloadTimers.set(key, setTimeout(() => {
      this.reloadTimers.delete(key);
      this.onReload(absolutePath);
    }, 300));
  }
}
