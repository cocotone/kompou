import { defineCustomAction } from "kompou";

// Deferred / rollback custom action: runs inside the install script. It cannot
// read most properties; everything it needs arrives in `session.data`
// (CustomActionData), formatted from the action's `data` template.
export default defineCustomAction((session) => {
  const [folder, version] = session.data.split("|");
  if (session.mode === "rollback") {
    session.log(`rolling back the install record for ${folder}`);
    return;
  }
  session.log(`recorded install of version ${version ?? "?"} in ${folder}`);
});
