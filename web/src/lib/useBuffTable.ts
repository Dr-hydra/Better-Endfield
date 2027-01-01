import { useEffect, useState } from "preact/hooks";
import {
  buffTableReady,
  buffTableVersion,
  ensureBuffTable,
  ensureFullBuffTable,
  missingFromLoadedTables,
  subscribeBuffTable,
} from "./buffTable";
import type { CombatRecord } from "../types";

/**
 * Loads the buff table for a record and returns a version that changes when it
 * arrives, so memoised displays recompute.
 *
 * The extended table is needed only when a record references an additional
 * status. Full snapshots keep these markers unless the writer chose a filter.
 */
export function useBuffTable(record: CombatRecord | null): number {
  const [version, setVersion] = useState(buffTableVersion);

  useEffect(() => subscribeBuffTable(() => setVersion(buffTableVersion())), []);
  useEffect(() => { void ensureBuffTable(); }, []);
  useEffect(() => {
    if (!record || !buffTableReady()) return;
    if (record.buffIntervals.some((interval) => missingFromLoadedTables(interval.buffId))) {
      void ensureFullBuffTable();
    }
  }, [record, version]);

  return version;
}
