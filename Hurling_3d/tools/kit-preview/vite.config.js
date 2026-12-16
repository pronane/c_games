import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { defineConfig } from 'vite';

const viewerDir = path.dirname(fileURLToPath(import.meta.url));
const projectRoot = path.resolve(viewerDir, '../..');

export default defineConfig({
  root: projectRoot,
  cacheDir: path.join(viewerDir, 'node_modules', '.vite'),
  appType: 'spa',
  plugins: [{
    name: 'kit-preview-root-route',
    configureServer(server) {
      server.middlewares.use((request, response, next) => {
        if (request.url === '/') {
          response.writeHead(302, { Location: '/tools/kit-preview/' });
          response.end();
          return;
        }
        next();
      });
    },
  }],
  server: {
    host: '0.0.0.0',
    port: 5173,
    strictPort: true,
    allowedHosts: true,
    fs: { allow: [projectRoot] },
  },
  build: {
    outDir: path.join(viewerDir, 'dist'),
    emptyOutDir: true,
    rollupOptions: {
      input: path.join(viewerDir, 'index.html'),
    },
  },
});
