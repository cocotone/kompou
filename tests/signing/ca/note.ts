// A script custom action, so that the package contains Kompou's custom action host (signed with the
// payload). The tests never install the package.
import { defineCustomAction } from "kompou";

export default defineCustomAction((session) => {
  session.log(`signing test: ${session.mode}`);
  return "success";
});
