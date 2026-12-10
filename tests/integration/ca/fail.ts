import { defineCustomAction } from "kompou";

// Deferred: fails the installation on purpose, so that everything done before it is rolled back.
// Rollback: notes that the rollback reached it.
export default defineCustomAction((session) => {
  if (session.mode === "rollback") {
    session.log("rolling back");
    return "success";
  }
  session.log("failing the installation on purpose (FAIL=1)");
  return "failure";
});
