// expect: KOMPOU1026
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  features: {
    Main: {
      conditions: [
        { level: 1, condition: "EXTRAS" },
        { level: 1, condition: "MORE_EXTRAS" },
      ],
    },
  },
});
