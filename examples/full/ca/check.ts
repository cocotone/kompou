import { defineCustomAction } from "kompou";

// Immediate custom action: runs in the user's context during the UI/execute
// sequence, can read and set properties.
export default defineCustomAction((session) => {
  const folder = session.property("INSTALLFOLDER");
  session.log(`installing into ${folder}`);
  const is64 = session.evaluateCondition("VersionNT64");
  session.setProperty("KOMPOU_EXAMPLE_CHECKED", is64 ? "64" : "32");
  return "success";
});
