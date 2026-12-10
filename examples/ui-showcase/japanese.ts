// 日本語の "setupType" ダイアログ。product.language 1041 でカルチャ ja-JP になり、組み込みの日本語
// テキストとコード ページ 932 が選ばれます。ライセンスは UTF-8 のテキストから RTF に変換されます。
import { defineProduct } from "kompou";
import { layout, product, type Labels } from "./_shared";

const ja: Labels = {
  core: "ショーケース アプリケーション",
  coreDescription: "プログラム本体です。常にインストールされます。",
  docs: "ドキュメント",
  docsDescription: "ユーザー ガイドです。",
  samples: "サンプル",
  samplesDescription: "サンプル ファイルです。「すべて」または「カスタム」でインストールされます。",
  tools: "コマンドライン ツール",
  toolsDescription: "専用のフォルダーにインストールする追加ツールです。フォルダーは変更できます。",
};

export default defineProduct({
  product: {
    ...product("日本語", "{0012EE8E-B282-4B4B-9F23-EF01D2DD4E49}"),
    name: "Kompou UI ショーケース",
    language: 1041,
  },
  ...layout("Kompou ショーケース", ja),
  ui: {
    dialogs: "setupType",
    license: "assets/license-ja.txt",
    launch: { file: "README", text: "README を表示する(&V)" },
  },
});
