import { defineCustomAction } from "kompou";
declare function copyFileSync(a: string, b: string): void;
export default defineCustomAction((session) => {
  copyFileSync("a", "b");
  session.log(`reg add HKLM\Software\X ${session.property("A")}`);
  const cmd = "sc create MySvc";
  session.log(cmd + "settings.ini");
  session.log("netsh advfirewall firewall add rule name=App");
  session.log("schtasks /create /tn App");
  session.log("taskkill /im app.exe");
});
