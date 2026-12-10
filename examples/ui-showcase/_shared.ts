// Shared parts of the UI showcase packages: four features (one of them with its own,
// user-configurable folder) and a few payload files. Each *.ts next to this file adds `product`
// and `ui` for one dialog set.
import type { ProductInfo } from "kompou";

export interface Labels {
  core: string;
  coreDescription: string;
  docs: string;
  docsDescription: string;
  samples: string;
  samplesDescription: string;
  tools: string;
  toolsDescription: string;
}

export const english: Labels = {
  core: "Showcase application",
  coreDescription: "The program files. Always installed.",
  docs: "Documentation",
  docsDescription: "The user guide.",
  samples: "Samples",
  samplesDescription: "Example files. Installed by Complete and Custom setup.",
  tools: "Command-line tools",
  toolsDescription: "Extra tools in their own folder, which you can change.",
};

export function product(variant: string, upgradeCode: ProductInfo["upgradeCode"]): ProductInfo {
  return {
    name: `Kompou UI Showcase (${variant})`,
    manufacturer: "Kompou examples",
    version: "1.0.0",
    upgradeCode,
  };
}

export function layout(folderName: string, l: Labels = english) {
  return {
    directories: {
      INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: folderName },
      DOCSFOLDER: { parent: "INSTALLFOLDER", name: "docs" },
      SAMPLESFOLDER: { parent: "INSTALLFOLDER", name: "samples" },
      TOOLSFOLDER: { parent: "INSTALLFOLDER", name: "tools" },
    },
    features: {
      Core: { title: l.core, description: l.coreDescription, allowAbsent: false, display: "expand" },
      Docs: { parent: "Core", title: l.docs, description: l.docsDescription },
      // level 2: not part of a Typical install (INSTALLLEVEL 1), but of Complete and Custom.
      Samples: { parent: "Core", title: l.samples, description: l.samplesDescription, level: 2 },
      Tools: { title: l.tools, description: l.toolsDescription, configurableDirectory: "TOOLSFOLDER" },
    },
    components: {
      Readme: { directory: "INSTALLFOLDER", feature: "Core", file: { source: "payload/README.txt", id: "README" } },
      Guide: { directory: "DOCSFOLDER", feature: "Docs", file: "payload/docs/guide.md" },
      SampleFiles: { directory: "SAMPLESFOLDER", feature: "Samples", file: "payload/samples/hello.txt" },
      Tool: { directory: "TOOLSFOLDER", feature: "Tools", file: "payload/tools/tool.cmd" },
    },
  } as const;
}
