import { defineCustomAction } from "kompou";

// Logs the length of the data, never the data itself: the point of the test is that no secret
// reaches the log.
export default defineCustomAction((session) => {
  session.log(`${session.mode}: ${session.data.length} characters of data`);
  return session.data.length > 0 ? "success" : "failure";
});
