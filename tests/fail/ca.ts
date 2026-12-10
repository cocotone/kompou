// expect: KOMPOU0202.*custom action script
// Not a definition: a custom action script used by missing-anchor.ts.
import { defineCustomAction } from "kompou";
export default defineCustomAction((session) => session.log("never runs"));
