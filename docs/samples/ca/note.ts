import { defineCustomAction } from "kompou";

export default defineCustomAction((session) => {
  session.log(`${session.mode}: ${session.data}`);
  return "success";
});
