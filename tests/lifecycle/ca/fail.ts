// Fails the installation on purpose (lifecycle test: FAIL=1), after the files and the registry
// values are in place, so that the rollback has something to undo.
import { defineCustomAction } from "kompou";

export default defineCustomAction((session) => {
  session.log(`failing the installation on purpose (FAIL=1, ${session.mode})`);
  return "failure";
});
