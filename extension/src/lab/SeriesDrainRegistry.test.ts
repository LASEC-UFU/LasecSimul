import { strict as assert } from "assert";
import { SeriesDrainRegistry, type SeriesDrain } from "./SeriesDrainRegistry";
import type { SeriesChunkDto } from "../ipc/CoreClient";

const registry = new SeriesDrainRegistry();
let first = 0, replacement = 0, blocked = false;
const drain: SeriesDrain = { subscriptionId: 7,
  request: () => blocked ? undefined : { subscriptionId: 7, sinceSeq: 0, sinceEventSeq: 0, columns: 1 },
  deliver: () => { first++; } };
const remove = registry.add(drain);
const old = registry.snapshot();assert.equal(old.requests.length, 1);
blocked = true;assert.equal(registry.snapshot().requests.length, 0, "pending consumers issue no redundant reads");
const chunk = { subscriptionId: 7 } as SeriesChunkDto;
old.deliver([chunk]);assert.equal(first, 1, "in-flight request still belongs to original consumer");
remove();registry.add({ ...drain, deliver: () => { replacement++; } });
old.deliver([chunk]);assert.equal(first, 1);assert.equal(replacement, 0, "reused subscription ID never receives old frame");
blocked = false;registry.snapshot().deliver([chunk]);assert.equal(replacement, 1);
console.log("SeriesDrainRegistry: PASS (pending, in-flight identity and reused subscription IDs)");
