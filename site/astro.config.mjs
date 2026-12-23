import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';
import { sidebar } from './paginas.mjs';

export default defineConfig({
  site: 'https://hacklaboriente.org',
  base: '/desktop-buddy',
  build: { format: 'file', assets: 'assets' },
  integrations: [
    starlight({
      title: 'Desktop Buddy',
      description: 'Un compañero de escritorio abierto y hackeable sobre ESP32, hecho por y para el HackLab Oriente.',
      locales: { root: { label: 'Español', lang: 'es' } },
      social: [{ icon: 'github', label: 'GitHub', href: 'https://github.com/HackLab-Oriente/desktop-buddy' }],
      customCss: ['./src/styles/buddy.css'],
      components: { PageTitle: './src/components/PageTitle.astro' },
      sidebar,
      pagination: true,
      lastUpdated: false,
    }),
  ],
});
