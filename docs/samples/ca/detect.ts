import { defineCustomAction } from "kompou";

export default defineCustomAction((session) => {
  const previous = session.property("SAMPLE_PREVIOUS");
  session.log(previous ? `previous value: ${previous}` : "first install");
  session.setProperty("SAMPLE_DETECTED", "1");
});
