import { useMemo, useState } from 'react';
import { Check, Copy, Download, FileCode2, FolderOpen, Search } from 'lucide-react';
import { PROJECT_FILES, ProjectFileEntry, TOTAL_BYTES, TOTAL_LINES } from '../projectFiles';

type GroupFilter = 'all' | 'include' | 'src' | 'scripts' | 'build';

const GROUP_LABELS: Record<GroupFilter, string> = {
  all: 'Toate',
  include: 'include/',
  src: 'src/',
  scripts: 'scripts/',
  build: 'Build & Docs',
};

export function CodeExplorer() {
  const [group, setGroup] = useState<GroupFilter>('all');
  const [query, setQuery] = useState('');
  const [selectedPath, setSelectedPath] = useState<string>(PROJECT_FILES[0]?.path || 'src/main.cpp');
  const [copied, setCopied] = useState(false);

  const filtered = useMemo(() => {
    const q = query.trim().toLowerCase();
    return PROJECT_FILES.filter((f) => {
      if (group !== 'all' && f.group !== group) return false;
      if (q && !f.path.toLowerCase().includes(q)) return false;
      return true;
    });
  }, [group, query]);

  const activeFile: ProjectFileEntry | undefined =
    PROJECT_FILES.find((f) => f.path === selectedPath) || filtered[0] || PROJECT_FILES[0];

  const handleCopy = async () => {
    if (!activeFile) return;
    try {
      await navigator.clipboard.writeText(activeFile.content);
      setCopied(true);
      window.setTimeout(() => setCopied(false), 1800);
    } catch {
      // Clipboard fallback omitted
    }
  };

  const handleDownloadSingle = () => {
    if (!activeFile) return;
    const blob = new Blob([activeFile.content], { type: 'text/plain;charset=utf-8' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = activeFile.path.split('/').pop() || 'file.txt';
    document.body.appendChild(a);
    a.click();
    document.body.removeChild(a);
    URL.revokeObjectURL(url);
  };

  return (
    <div className="mx-auto w-full max-w-[1440px]">
      <div className="mb-4 flex flex-wrap items-end justify-between gap-4">
        <div>
          <h1 className="font-display text-xl font-semibold text-[#F5F5F7]">
            Cod Sursă C++17 OpenOrbis PS4
          </h1>
          <p className="mt-0.5 text-sm text-[#A1A1AA] tabular-nums">
            {PROJECT_FILES.length} fișiere complete · {TOTAL_LINES.toLocaleString('ro-RO')} linii ·{' '}
            {(TOTAL_BYTES / 1024).toFixed(1)} KB · Zero dependențe externe lipsă
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-1 rounded-md border border-[#262630] bg-[#16161C] p-1">
          {(['all', 'include', 'src', 'scripts', 'build'] as GroupFilter[]).map((g) => (
            <button
              key={g}
              type="button"
              onClick={() => setGroup(g)}
              className={`rounded px-3 py-1.5 text-xs font-medium transition-colors whitespace-nowrap shrink-0 ${
                group === g ? 'bg-[#E50914] text-white' : 'text-[#A1A1AA] hover:text-white'
              }`}
            >
              {GROUP_LABELS[g]}
            </button>
          ))}
        </div>
      </div>

      <div className="grid grid-cols-1 overflow-hidden rounded-lg border border-[#262630] bg-[#16161C] lg:grid-cols-12">
        {/* Left File Tree */}
        <aside className="flex max-h-[700px] flex-col border-b border-[#262630] bg-[#0E0E12] lg:col-span-3 lg:border-b-0 lg:border-r">
          <div className="border-b border-[#262630] p-3">
            <div className="relative">
              <Search className="pointer-events-none absolute left-3 top-2.5 h-3.5 w-3.5 text-[#71717A]" />
              <input
                type="text"
                value={query}
                onChange={(e) => setQuery(e.target.value)}
                placeholder="Filtrează fișiere..."
                className="w-full rounded border border-[#262630] bg-[#16161C] py-1.5 pl-8 pr-3 text-xs text-[#F5F5F7] placeholder:text-[#71717A] focus:border-[#E50914] focus:outline-none"
              />
            </div>
          </div>

          <div className="flex-1 overflow-y-auto p-2">
            {filtered.length === 0 ? (
              <div className="px-3 py-6 text-center text-xs text-[#A1A1AA]">
                Niciun fișier găsit pentru „{query}”.
              </div>
            ) : (
              <ul className="space-y-0.5">
                {filtered.map((f) => {
                  const isActive = activeFile?.path === f.path;
                  return (
                    <li key={f.path}>
                      <button
                        type="button"
                        onClick={() => setSelectedPath(f.path)}
                        className={`flex w-full items-center justify-between rounded px-3 py-2 text-left text-xs transition-colors ${
                          isActive
                            ? 'bg-[#16161C] font-semibold text-[#F5F5F7] ring-1 ring-[#E50914]'
                            : 'text-[#A1A1AA] hover:bg-[#16161C]/60 hover:text-[#F5F5F7]'
                        }`}
                      >
                        <span className="flex items-center gap-2 truncate">
                          <FileCode2 className={`h-3.5 w-3.5 shrink-0 ${isActive ? 'text-[#E50914]' : 'text-[#71717A]'}`} />
                          <span className="truncate font-mono">{f.path}</span>
                        </span>
                        <span className="ml-2 shrink-0 font-mono text-[11px] tabular-nums text-[#71717A]">
                          {f.lines}
                        </span>
                      </button>
                    </li>
                  );
                })}
              </ul>
            )}
          </div>
        </aside>

        {/* Right Code Viewer */}
        <section className="flex max-h-[700px] flex-col bg-[#0A0A0D] lg:col-span-9">
          {activeFile ? (
            <>
              <div className="flex flex-wrap items-center justify-between gap-3 border-b border-[#262630] bg-[#16161C] px-4 py-3">
                <div className="flex items-center gap-2.5 text-xs">
                  <FolderOpen className="h-4 w-4 text-[#E50914]" />
                  <span className="font-mono font-semibold text-[#F5F5F7]">{activeFile.path}</span>
                  <span className="text-[#71717A]">·</span>
                  <span className="font-mono tabular-nums text-[#A1A1AA]">{activeFile.lines} linii</span>
                  <span className="text-[#71717A]">·</span>
                  <span className="font-mono tabular-nums text-[#A1A1AA]">
                    {(activeFile.bytes / 1024).toFixed(1)} KB
                  </span>
                </div>

                <div className="flex items-center gap-2">
                  <button
                    type="button"
                    onClick={handleCopy}
                    className="inline-flex items-center gap-1.5 rounded border border-[#262630] bg-[#0A0A0D] px-3 py-1.5 text-xs font-medium text-[#F5F5F7] hover:border-[#E50914]"
                  >
                    {copied ? <Check className="h-3.5 w-3.5 text-[#16A34A]" /> : <Copy className="h-3.5 w-3.5" />}
                    {copied ? 'Copiat' : 'Copiază'}
                  </button>
                  <button
                    type="button"
                    onClick={handleDownloadSingle}
                    className="inline-flex items-center gap-1.5 rounded border border-[#262630] bg-[#0A0A0D] px-3 py-1.5 text-xs font-medium text-[#F5F5F7] hover:border-[#E50914]"
                  >
                    <Download className="h-3.5 w-3.5" />
                    Descarcă fișier
                  </button>
                </div>
              </div>

              <div className="flex-1 overflow-auto p-4">
                <pre className="font-mono text-xs leading-relaxed text-[#E4E4E7]">
                  <code>{activeFile.content}</code>
                </pre>
              </div>
            </>
          ) : (
            <div className="p-8 text-sm text-[#A1A1AA]">Selectează un fișier din stânga.</div>
          )}
        </section>
      </div>
    </div>
  );
}
