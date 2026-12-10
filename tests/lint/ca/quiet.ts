import { defineCustomAction } from "kompou";
// copy the files, then del old ones and edit settings.ini (comments must not trigger the lint)
export default defineCustomAction((session) => {
  const copy = session.property("INSTALLFOLDER");
  const move = /HKEY_[A-Z]+/.test(copy);
  session.log(`will copy files to ${copy} and move on: ${move}`);
});
