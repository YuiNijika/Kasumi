export const TEMPLATE_SPECS = Object.freeze([
  {
    name: 'basic',
    label: 'Basic',
    description: 'TypeScript + Vite'
  },
  {
    name: 'react',
    label: 'React',
    description: 'React + TypeScript + Vite'
  },
  {
    name: 'vue',
    label: 'Vue',
    description: 'Vue + TypeScript + Vite'
  },
  {
    name: 'nextjs',
    label: 'Next.js',
    description: 'App Router + static export'
  },
  {
    name: 'nuxtjs',
    label: 'Nuxt',
    description: 'Nuxt + static generation'
  },
  {
    name: 'basic-workspace',
    label: 'Basic · Workspace',
    description: '标题栏 + 侧栏 + 主面板，无框架依赖'
  },
  {
    name: 'react-workspace',
    label: 'React · Workspace',
    description: '标题栏 + 侧栏 + 主面板，React'
  },
  {
    name: 'vue-workspace',
    label: 'Vue · Workspace',
    description: '标题栏 + 侧栏 + 主面板，Vue'
  }
]);

const TEMPLATE_ALIASES = new Map([
  ['next', 'nextjs'],
  ['nuxt', 'nuxtjs']
]);

const TEMPLATE_NAMES = new Set(TEMPLATE_SPECS.map((spec) => spec.name));

export function templateNames() {
  return [...TEMPLATE_NAMES];
}

export function normalizeTemplateName(name) {
  if (!/^[a-z0-9-]+$/.test(name)) {
    return undefined;
  }
  const canonical = TEMPLATE_ALIASES.get(name) ?? name;
  return TEMPLATE_NAMES.has(canonical) ? canonical : undefined;
}
