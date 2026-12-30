export interface ProjectFileEntry {
  path: string;
  group: 'include' | 'src' | 'scripts' | 'build';
  language: 'cpp' | 'python' | 'powershell' | 'makefile' | 'markdown';
  content: string;
  lines: number;
  bytes: number;
}

const rawModules = import.meta.glob<string>(
  [
    '/include/*.hpp',
    '/src/*.cpp',
    '/scripts/generate_assets.py',
    '/build-ps4.ps1',
    '/Makefile',
    '/README-PS4.md',
  ],
  { query: '?raw', import: 'default', eager: true }
);

function detectGroup(cleanPath: string): ProjectFileEntry['group'] {
  if (cleanPath.startsWith('include/')) return 'include';
  if (cleanPath.startsWith('src/')) return 'src';
  if (cleanPath.startsWith('scripts/')) return 'scripts';
  return 'build';
}

function detectLanguage(cleanPath: string): ProjectFileEntry['language'] {
  if (cleanPath.endsWith('.hpp') || cleanPath.endsWith('.cpp')) return 'cpp';
  if (cleanPath.endsWith('.py')) return 'python';
  if (cleanPath.endsWith('.ps1')) return 'powershell';
  if (cleanPath === 'Makefile') return 'makefile';
  return 'markdown';
}

const GROUP_ORDER: Record<ProjectFileEntry['group'], number> = {
  include: 0,
  src: 1,
  scripts: 2,
  build: 3,
};

export const PROJECT_FILES: ProjectFileEntry[] = Object.entries(rawModules)
  .map(([rawPath, content]) => {
    const cleanPath = rawPath.replace(/^\//, '');
    const text = typeof content === 'string' ? content : '';
    return {
      path: cleanPath,
      group: detectGroup(cleanPath),
      language: detectLanguage(cleanPath),
      content: text,
      lines: text ? text.split('\n').length : 0,
      bytes: new TextEncoder().encode(text).length,
    };
  })
  .sort((a, b) => {
    if (GROUP_ORDER[a.group] !== GROUP_ORDER[b.group]) {
      return GROUP_ORDER[a.group] - GROUP_ORDER[b.group];
    }
    return a.path.localeCompare(b.path);
  });

export const TOTAL_LINES = PROJECT_FILES.reduce((sum, f) => sum + f.lines, 0);
export const TOTAL_BYTES = PROJECT_FILES.reduce((sum, f) => sum + f.bytes, 0);
