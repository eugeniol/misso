import { defineConfig } from 'vite'
import react from '@vitejs/plugin-react'
import { viteSingleFile } from 'vite-plugin-singlefile'

// One self-contained index.html (JS + CSS inlined), so the ESP32 can serve it
// from flash with no other files and no internet.
export default defineConfig({
  plugins: [react(), viteSingleFile()],
  // the app imports ../data/*.json (the repo's real files)
  server: { fs: { allow: ['..'] } },
  // Preact's React-compatible layer instead of react-dom: same code, ~10x smaller
  resolve: {
    alias: {
      'react-dom/client': 'preact/compat/client',
      'react-dom': 'preact/compat',
      'react/jsx-runtime': 'preact/jsx-runtime',
      'react/jsx-dev-runtime': 'preact/jsx-runtime',
      react: 'preact/compat',
    },
  },
  build: { target: 'es2020', assetsInlineLimit: 100000000, cssCodeSplit: false },
})
