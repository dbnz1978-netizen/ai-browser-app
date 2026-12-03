import react from "@vitejs/plugin-react";
import { defineConfig, externalizeDepsPlugin } from "electron-vite";

export default defineConfig({
  main: {
    plugins: [externalizeDepsPlugin()]
  },
  preload: {
    plugins: [externalizeDepsPlugin()],
    build: {
      rollupOptions: {
        output: {
          format: "es",
          entryFileNames: "index.mjs"
        }
      }
    }
  },
  renderer: {
    base: "./",
    plugins: [react()]
  }
});
