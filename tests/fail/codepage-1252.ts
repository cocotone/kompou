// expect: KOMPOU3001
// Japanese text does not fit the default code page (1252); the fix is product.codepage: 932.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "日本語", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
});
