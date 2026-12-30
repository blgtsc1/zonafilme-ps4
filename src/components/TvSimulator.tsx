import React, { useEffect, useMemo, useRef, useState } from 'react';
import {
  Clock,
  Film,
  Heart,
  Home,
  Play,
  RefreshCw,
  Search,
  Settings,
  Tv,
  ArrowLeft,
  Subtitles,
  Shuffle,
  Pause,
  Info,
} from 'lucide-react';

interface ApiMovie {
  id: string;
  title: string;
  slug: string;
  year: number;
  genres: string[];
  duration: string;
  description: string;
  cast: string;
  posterUrl: string;
  backdropUrl: string;
  watchUrl: string;
  rating: number;
  quality: string;
  hasSubtitle: boolean;
  isDubbed: boolean;
  createdAtIso: string;
}

interface ApiEpisode {
  id: string;
  seasonNumber: number;
  episodeNumber: number;
  title: string;
  watchUrl: string;
  subtitleUrl?: string;
  duration: string;
}

interface ApiSeries {
  id: string;
  title: string;
  slug: string;
  year: number;
  genres: string[];
  description: string;
  posterUrl: string;
  backdropUrl: string;
  rating: number;
  episodes: ApiEpisode[];
}

interface HistoryEntry {
  kind: 'movie' | 'series';
  slug: string;
  title: string;
  posterUrl: string;
  positionSec: number;
  durationSec: number;
  seasonNumber?: number;
  episodeNumber?: number;
  updatedAt: number;
}

type SidebarId = 'home' | 'movies' | 'series' | 'search' | 'favorites' | 'history' | 'settings';

const KB_ROWS = [
  ['1', '2', '3', '4', '5', '6', '7', '8', '9', '0'],
  ['Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P'],
  ['A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', 'Ă'],
  ['Z', 'X', 'C', 'V', 'B', 'N', 'M', 'Â', 'Î', 'Ș'],
  ['Ț', 'SPAȚIU', 'ȘTERGE', 'GOLEȘTE'],
];

function normalizeUrl(raw?: string): string {
  if (!raw) return '';
  if (raw.startsWith('http://') || raw.startsWith('https://')) return raw;
  if (raw.startsWith('//')) return 'https:' + raw;
  if (raw.startsWith('/')) return 'https://zonafilme.com' + raw;
  return 'https://zonafilme.com/' + raw;
}

function formatTime(sec: number): string {
  const s = Math.max(0, Math.floor(sec));
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const rem = s % 60;
  if (h > 0) return `${h}:${String(m).padStart(2, '0')}:${String(rem).padStart(2, '0')}`;
  return `${String(m).padStart(2, '0')}:${String(rem).padStart(2, '0')}`;
}

function PosterCard({
  title,
  year,
  rating,
  posterUrl,
  quality,
  subtitleLabel,
  progress,
  isFav,
  onClick,
  onToggleFav,
}: {
  title: string;
  year?: number;
  rating?: number;
  posterUrl?: string;
  quality?: string;
  subtitleLabel?: string;
  progress?: number;
  isFav: boolean;
  onClick: () => void;
  onToggleFav: (e: React.MouseEvent) => void;
}) {
  const [imgErr, setImgErr] = useState(false);

  return (
    <button
      type="button"
      onClick={onClick}
      className="group relative aspect-[2/3] w-full overflow-hidden rounded bg-[#16161C] text-left border border-[#262630] transition-transform duration-150 hover:scale-[1.03] hover:border-[#E50914] hover:ring-2 hover:ring-[#E50914] focus-visible:outline-none focus-visible:ring-4 focus-visible:ring-[#E50914]"
    >
      {posterUrl && !imgErr ? (
        <img
          src={posterUrl}
          alt={title}
          referrerPolicy="no-referrer"
          loading="lazy"
          onError={() => setImgErr(true)}
          className="h-full w-full object-cover"
        />
      ) : (
        <div className="flex h-full w-full flex-col items-center justify-center bg-gradient-to-b from-[#1E1E28] to-[#121218] p-3 text-center">
          <Film className="mb-2 h-6 w-6 text-[#A1A1AA]" />
          <span className="line-clamp-3 text-xs font-medium text-[#A1A1AA]">{title}</span>
        </div>
      )}

      <div className="pointer-events-none absolute inset-x-0 bottom-0 h-24 bg-gradient-to-t from-[#0A0A0D] via-[#0A0A0D]/80 to-transparent" />

      {typeof rating === 'number' && rating > 0 && (
        <div className="absolute left-2 top-2 bg-[#0A0A0D]/85 px-1.5 py-0.5 text-[11px] font-semibold tabular-nums text-[#F5C518] border border-[#F5C518]/60">
          {rating.toFixed(1)}
        </div>
      )}

      <div className="absolute right-2 top-2 flex items-center gap-1">
        {quality && (
          <span className="bg-[#0A0A0D]/85 px-1.5 py-0.5 text-[10px] font-semibold text-[#F5F5F7]">
            {quality}
          </span>
        )}
        <span
          role="button"
          tabIndex={-1}
          title={isFav ? 'Elimină din Favorite' : 'Adaugă la Favorite'}
          onClick={onToggleFav}
          className={`flex h-6 w-6 items-center justify-center transition-colors ${
            isFav ? 'bg-[#E50914] text-white' : 'bg-[#0A0A0D]/80 text-[#A1A1AA] hover:text-white'
          }`}
        >
          <Heart className={`h-3.5 w-3.5 ${isFav ? 'fill-current' : ''}`} />
        </span>
      </div>

      <div className="absolute inset-x-2 bottom-2.5">
        <div className="truncate text-xs font-semibold text-[#F5F5F7]">{title}</div>
        <div className="mt-0.5 truncate text-[11px] text-[#A1A1AA] tabular-nums">
          {[year ? String(year) : null, subtitleLabel].filter(Boolean).join(' · ')}
        </div>
      </div>

      {typeof progress === 'number' && progress > 0.01 && (
        <div className="absolute inset-x-0 bottom-0 h-1 bg-white/20">
          <div className="h-full bg-[#E50914]" style={{ width: `${Math.min(100, progress * 100)}%` }} />
        </div>
      )}
    </button>
  );
}

export function TvSimulator() {
  const [tab, setTab] = useState<SidebarId>('home');
  const [movies, setMovies] = useState<ApiMovie[]>([]);
  const [seriesList, setSeriesList] = useState<ApiSeries[]>([]);
  const [loading, setLoading] = useState(true);
  const [errorMsg, setErrorMsg] = useState<string | null>(null);

  const [movieGenre, setMovieGenre] = useState('Toate');
  const [seriesGenre, setSeriesGenre] = useState('Toate');
  const [searchQuery, setSearchQuery] = useState('');

  const [favorites, setFavorites] = useState<string[]>(() => {
    try {
      return JSON.parse(localStorage.getItem('zf_ps4_favs') || '[]');
    } catch {
      return [];
    }
  });

  const [history, setHistory] = useState<HistoryEntry[]>(() => {
    try {
      return JSON.parse(localStorage.getItem('zf_ps4_hist') || '[]');
    } catch {
      return [];
    }
  });

  const [defaultProxy, setDefaultProxy] = useState(false);
  const [subtitleSize, setSubtitleSize] = useState<'Mic' | 'Mediu' | 'Mare'>('Mediu');
  const [subtitlesEnabled, setSubtitlesEnabled] = useState(true);

  const [selectedMovie, setSelectedMovie] = useState<ApiMovie | null>(null);
  const [selectedSeries, setSelectedSeries] = useState<ApiSeries | null>(null);
  const [selectedSeason, setSelectedSeason] = useState(1);

  // Player preview state (demonstrating strict PS4 OSD auto-hide & controls)
  const [playingTitle, setPlayingTitle] = useState<string | null>(null);
  const [playingSubtitleInfo, setPlayingSubtitleInfo] = useState<string>('');
  const [playingUsingProxy, setPlayingUsingProxy] = useState(false);
  const [playerPaused, setPlayerPaused] = useState(false);
  const [playerTime, setPlayerTime] = useState(184);
  const [playerDuration] = useState(6420);
  const [subOffset, setSubOffset] = useState(0);
  const [osdVisible, setOsdVisible] = useState(false);
  const [osdDetails, setOsdDetails] = useState(false);
  const osdTimerRef = useRef<number | null>(null);

  const fetchCatalog = async () => {
    setLoading(true);
    setErrorMsg(null);
    try {
      const [mRes, sRes] = await Promise.all([
        fetch('https://zonafilme.com/api/movies/catalog'),
        fetch('https://zonafilme.com/api/series'),
      ]);
      if (!mRes.ok && !sRes.ok) {
        throw new Error(`HTTP ${mRes.status} / ${sRes.status}`);
      }
      const mData = mRes.ok ? await mRes.json() : { movies: [] };
      const sData = sRes.ok ? await sRes.json() : { series: [] };

      const normalizedMovies: ApiMovie[] = (mData.movies || []).map((m: ApiMovie) => ({
        ...m,
        genres: Array.isArray(m.genres) ? m.genres : [],
        posterUrl: normalizeUrl(m.posterUrl),
        backdropUrl: normalizeUrl(m.backdropUrl),
        watchUrl: normalizeUrl(m.watchUrl),
      }));

      const normalizedSeries: ApiSeries[] = (sData.series || []).map((s: ApiSeries) => ({
        ...s,
        genres: Array.isArray(s.genres) ? s.genres : [],
        posterUrl: normalizeUrl(s.posterUrl),
        backdropUrl: normalizeUrl(s.backdropUrl),
        episodes: Array.isArray(s.episodes) ? s.episodes : [],
      }));

      setMovies(normalizedMovies);
      setSeriesList(normalizedSeries);
    } catch (err) {
      setErrorMsg(
        err instanceof Error
          ? `Conexiune live indisponibilă în browser (${err.message}). Pe PS4 aplicația nativă folosește libcurl + cacert.pem fără restricții browser.`
          : 'Nu s-a putut încărca catalogul live zonafilme.com.'
      );
    } finally {
      setLoading(false);
    }
  };

  useEffect(() => {
    fetchCatalog();
  }, []);

  // Tick playback simulation & auto-hide OSD after 4s
  useEffect(() => {
    if (!playingTitle || playerPaused) return;
    const id = window.setInterval(() => {
      setPlayerTime((t) => (t + 1 < playerDuration ? t + 1 : 0));
    }, 1000);
    return () => window.clearInterval(id);
  }, [playingTitle, playerPaused, playerDuration]);

  const revealOsd = (showDetailsPanel = false) => {
    setOsdVisible(true);
    if (showDetailsPanel) setOsdDetails(true);
    if (osdTimerRef.current) window.clearTimeout(osdTimerRef.current);
    osdTimerRef.current = window.setTimeout(() => {
      setOsdVisible(false);
      setOsdDetails(false);
    }, 4000);
  };

  const toggleFav = (key: string) => {
    setFavorites((prev) => {
      const next = prev.includes(key) ? prev.filter((k) => k !== key) : [key, ...prev];
      localStorage.setItem('zf_ps4_favs', JSON.stringify(next));
      return next;
    });
  };

  const recordHistory = (entry: HistoryEntry) => {
    setHistory((prev) => {
      const filtered = prev.filter((h) => !(h.kind === entry.kind && h.slug === entry.slug));
      const next = [entry, ...filtered].slice(0, 40);
      localStorage.setItem('zf_ps4_hist', JSON.stringify(next));
      return next;
    });
  };

  const startPlayback = (title: string, subInfo: string, histEntry: HistoryEntry) => {
    recordHistory(histEntry);
    setPlayingTitle(title);
    setPlayingSubtitleInfo(subInfo);
    setPlayingUsingProxy(defaultProxy);
    setPlayerPaused(false);
    setPlayerTime(histEntry.positionSec || 120);
    setSubOffset(0);
    // CRITICAL PS4 behavior: OSD starts hidden immediately upon playback start
    setOsdVisible(false);
    setOsdDetails(false);
  };

  // Sorted strictly descending by createdAtIso for "Adăugate recent"
  const recentMovies = useMemo(() => {
    return [...movies].sort((a, b) => (b.createdAtIso || '').localeCompare(a.createdAtIso || ''));
  }, [movies]);

  const topMovies = useMemo(() => {
    return [...movies].sort((a, b) => (b.rating || 0) - (a.rating || 0));
  }, [movies]);

  const popularSeries = useMemo(() => {
    return [...seriesList].sort((a, b) => (b.rating || 0) - (a.rating || 0));
  }, [seriesList]);

  const movieGenres = useMemo(() => {
    const set = new Set<string>();
    movies.forEach((m) => m.genres.forEach((g) => set.add(g)));
    return ['Toate', ...Array.from(set).sort()];
  }, [movies]);

  const seriesGenres = useMemo(() => {
    const set = new Set<string>();
    seriesList.forEach((s) => s.genres.forEach((g) => set.add(g)));
    return ['Toate', ...Array.from(set).sort()];
  }, [seriesList]);

  const filteredMovies = useMemo(() => {
    if (movieGenre === 'Toate') return movies;
    return movies.filter((m) => m.genres.includes(movieGenre));
  }, [movies, movieGenre]);

  const filteredSeries = useMemo(() => {
    if (seriesGenre === 'Toate') return seriesList;
    return seriesList.filter((s) => s.genres.includes(seriesGenre));
  }, [seriesList, seriesGenre]);

  const searchMatches = useMemo(() => {
    const q = searchQuery.trim().toLowerCase();
    if (!q) return [];
    const mHits = movies
      .filter((m) => m.title.toLowerCase().includes(q))
      .map((m) => ({
        kind: 'movie' as const,
        slug: m.slug,
        title: m.title,
        year: m.year,
        rating: m.rating,
        posterUrl: m.posterUrl,
        quality: m.quality || 'HD',
        rawMovie: m,
      }));
    const sHits = seriesList
      .filter((s) => s.title.toLowerCase().includes(q))
      .map((s) => ({
        kind: 'series' as const,
        slug: s.slug,
        title: s.title,
        year: s.year,
        rating: s.rating,
        posterUrl: s.posterUrl,
        quality: 'SERIAL',
        rawSeries: s,
      }));
    return [...mHits, ...sHits];
  }, [searchQuery, movies, seriesList]);

  const heroMovie = recentMovies[0] || movies[0] || null;

  const sidebarItems: { id: SidebarId; label: string; icon: React.ComponentType<{ className?: string }> }[] = [
    { id: 'home', label: 'Acasă', icon: Home },
    { id: 'movies', label: 'Filme', icon: Film },
    { id: 'series', label: 'Seriale', icon: Tv },
    { id: 'search', label: 'Căutare', icon: Search },
    { id: 'favorites', label: 'Favorite', icon: Heart },
    { id: 'history', label: 'Istoric', icon: Clock },
    { id: 'settings', label: 'Setări', icon: Settings },
  ];

  const subtitleFontClass =
    subtitleSize === 'Mic' ? 'text-sm' : subtitleSize === 'Mare' ? 'text-xl' : 'text-base';

  return (
    <div className="mx-auto w-full max-w-[1440px]">
      <div className="mb-4 flex flex-wrap items-center justify-between gap-4">
        <div>
          <h1 className="font-display text-xl font-semibold text-[#F5F5F7]">
            Previzualizare Interfață TV 1080p
          </h1>
          <p className="mt-0.5 text-sm text-[#A1A1AA]">
            Simulare live a meniurilor 10-foot UI cu catalog real de pe zonafilme.com · ZNFL00001 · Safe-area 48px
          </p>
        </div>
        <button
          type="button"
          onClick={fetchCatalog}
          className="inline-flex items-center gap-2 rounded-md border border-[#262630] bg-[#16161C] px-3.5 py-2 text-xs font-medium text-[#F5F5F7] transition-colors hover:border-[#E50914] hover:text-white whitespace-nowrap shrink-0"
        >
          <RefreshCw className={`h-3.5 w-3.5 ${loading ? 'animate-spin' : ''}`} />
          Reîncarcă catalogul live
        </button>
      </div>

      {/* 16:9 TV Frame */}
      <div className="relative overflow-hidden rounded-lg border border-[#262630] bg-[#0A0A0D] shadow-2xl">
        {/* Player Fullscreen Overlay */}
        {playingTitle ? (
          <div
            onClick={() => revealOsd(false)}
            className="relative flex aspect-[16/9] w-full cursor-pointer flex-col justify-between bg-black select-none"
          >
            {/* Simulated cinema video canvas */}
            <div className="absolute inset-0 bg-[radial-gradient(ellipse_at_center,_#1a1418_0%,_#060608_75%)]" />
            <div className="relative z-10 flex flex-1 flex-col items-center justify-center p-8 text-center">
              <p className="font-display text-2xl font-semibold text-white/90">{playingTitle}</p>
              {playingSubtitleInfo && (
                <p className="mt-1 text-sm text-[#A1A1AA]">{playingSubtitleInfo}</p>
              )}
              <p className="mt-4 text-xs text-[#A1A1AA]">
                {osdVisible
                  ? 'OSD activ — se ascunde automat după 4 secunde de redare'
                  : 'OSD ascuns automat la pornire · Click oriunde sau apasă Options pentru a afișa controalele'}
              </p>
            </div>

            {/* Romanian Subtitle Preview */}
            {subtitlesEnabled && (
              <div className="pointer-events-none relative z-10 mb-6 flex justify-center px-10">
                <div className={`bg-black/75 px-4 py-1.5 font-semibold text-[#F5F5F7] ${subtitleFontClass}`}>
                  „Diacritice românești active: ă, â, î, ș, ț — sincronizare {subOffset >= 0 ? `+${subOffset.toFixed(1)}s` : `${subOffset.toFixed(1)}s`}”
                </div>
              </div>
            )}

            {/* Auto-Hiding OSD */}
            {osdVisible && (
              <div
                onClick={(e) => e.stopPropagation()}
                className="relative z-20 flex flex-col justify-between"
              >
                {/* Top OSD bar */}
                <div className="fixed-none absolute inset-x-0 -top-[calc(100%-150px)]" />
                <div className="bg-gradient-to-t from-black via-black/90 to-transparent px-8 pb-6 pt-8">
                  <div className="mb-3 flex flex-wrap items-center justify-between gap-3">
                    <div className="flex items-center gap-3">
                      <button
                        type="button"
                        onClick={() => {
                          setPlayerPaused((p) => !p);
                          revealOsd(false);
                        }}
                        className="inline-flex items-center gap-1.5 bg-[#E50914] px-3 py-1.5 text-xs font-semibold text-white"
                      >
                        {playerPaused ? <Play className="h-3.5 w-3.5" /> : <Pause className="h-3.5 w-3.5" />}
                        {playerPaused ? 'PAUZĂ' : 'REDARE'}
                      </button>
                      <span className="font-mono text-sm font-semibold tabular-nums text-[#F5F5F7]">
                        {formatTime(playerTime)} / {formatTime(playerDuration)}
                      </span>
                      <span className="text-xs text-[#A1A1AA]">
                        Sursă: {playingUsingProxy ? 'Proxy HLS zonafilme.com' : 'Direct'}
                      </span>
                    </div>

                    <div className="flex flex-wrap items-center gap-2">
                      <button
                        type="button"
                        onClick={() => {
                          setPlayerTime((t) => Math.max(0, t - 15));
                          revealOsd(false);
                        }}
                        className="border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#E50914]"
                      >
                        L1 -15s
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          setPlayerTime((t) => Math.min(playerDuration, t + 15));
                          revealOsd(false);
                        }}
                        className="border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#E50914]"
                      >
                        R1 +15s
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          setSubOffset((v) => Number((v - 0.5).toFixed(1)));
                          revealOsd(false);
                        }}
                        className="border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#E50914]"
                      >
                        Sub -0.5s
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          setSubOffset((v) => Number((v + 0.5).toFixed(1)));
                          revealOsd(false);
                        }}
                        className="border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#E50914]"
                      >
                        Sub +0.5s
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          if (!subtitlesEnabled) {
                            setSubtitlesEnabled(true);
                            setSubtitleSize('Mic');
                          } else if (subtitleSize === 'Mic') setSubtitleSize('Mediu');
                          else if (subtitleSize === 'Mediu') setSubtitleSize('Mare');
                          else setSubtitlesEnabled(false);
                          revealOsd(false);
                        }}
                        className="inline-flex items-center gap-1 border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#E50914]"
                      >
                        <Subtitles className="h-3.5 w-3.5" />
                        △ {subtitlesEnabled ? subtitleSize : 'Oprit'}
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          setPlayingUsingProxy((v) => !v);
                          revealOsd(false);
                        }}
                        className="inline-flex items-center gap-1 border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#F5C518]"
                      >
                        <Shuffle className="h-3.5 w-3.5" />
                        □ {playingUsingProxy ? 'Proxy' : 'Direct'}
                      </button>
                      <button
                        type="button"
                        onClick={() => setOsdDetails((d) => !d)}
                        className="inline-flex items-center gap-1 border border-[#262630] bg-[#16161C] px-2.5 py-1 text-xs text-[#F5F5F7] hover:border-[#E50914]"
                      >
                        <Info className="h-3.5 w-3.5" />
                        Options
                      </button>
                      <button
                        type="button"
                        onClick={() => setPlayingTitle(null)}
                        className="border border-[#E50914] bg-[#E50914]/20 px-2.5 py-1 text-xs font-medium text-white hover:bg-[#E50914]"
                      >
                        O Ieșire
                      </button>
                    </div>
                  </div>

                  {osdDetails && (
                    <div className="mb-3 border border-[#262630] bg-[#16161C]/95 p-3 text-xs text-[#A1A1AA] tabular-nums">
                      Video: 1920x1080 (h264 YUV420P) · Audio: AAC 48kHz Stereo (SceAudioOut) · Sursă:{' '}
                      {playingUsingProxy ? 'https://zonafilme.com/api/hls-proxy?url=...' : 'Direct HLS/MP4'} · Subtitrare RO:{' '}
                      {subtitlesEnabled ? `Pornită (${subtitleSize})` : 'Oprită'}
                    </div>
                  )}

                  <div className="h-2 w-full bg-white/20">
                    <div
                      className="h-full bg-[#E50914]"
                      style={{ width: `${(playerTime / playerDuration) * 100}%` }}
                    />
                  </div>
                </div>
              </div>
            )}
          </div>
        ) : (
          /* Standard 1080p Browse & Detail Layout */
          <div className="flex min-h-[680px] bg-[#0A0A0D]">
            {/* 240px Left Sidebar */}
            <aside className="flex w-[220px] shrink-0 flex-col justify-between border-r border-[#262630] bg-[#0E0E12] p-5">
              <div>
                <div className="mb-7 px-2">
                  <div className="font-display text-xl font-bold tracking-tight">
                    <span className="text-[#E50914]">ZONA</span>
                    <span className="text-[#F5F5F7]">FILME</span>
                  </div>
                  <div className="mt-0.5 text-[11px] text-[#A1A1AA]">PS4 · 1920×1080</div>
                </div>

                <nav className="space-y-1">
                  {sidebarItems.map((item) => {
                    const Icon = item.icon;
                    const active = tab === item.id && !selectedMovie && !selectedSeries;
                    return (
                      <button
                        key={item.id}
                        type="button"
                        onClick={() => {
                          setSelectedMovie(null);
                          setSelectedSeries(null);
                          setTab(item.id);
                        }}
                        className={`flex w-full items-center gap-3 rounded px-3 py-2.5 text-sm font-medium transition-colors ${
                          active
                            ? 'bg-[#16161C] text-[#F5F5F7] ring-1 ring-[#E50914]'
                            : 'text-[#A1A1AA] hover:bg-[#16161C]/60 hover:text-[#F5F5F7]'
                        }`}
                      >
                        <Icon className={`h-4 w-4 ${active ? 'text-[#E50914]' : 'text-[#A1A1AA]'}`} />
                        <span>{item.label}</span>
                      </button>
                    );
                  })}
                </nav>
              </div>

              <div className="px-2 text-[11px] text-[#A1A1AA] tabular-nums">
                <div>zonafilme.com</div>
                <div className="mt-0.5 text-[#71717A]">ZNFL00001 · v1.0.0</div>
              </div>
            </aside>

            {/* Main 10-foot Content Viewport */}
            <main className="flex-1 overflow-y-auto p-6">
              {errorMsg && (
                <div className="mb-5 flex items-center justify-between gap-4 border border-[#E50914]/50 bg-[#16161C] px-4 py-3 text-sm text-[#F5F5F7]">
                  <span>{errorMsg}</span>
                  <button
                    type="button"
                    onClick={fetchCatalog}
                    className="bg-[#E50914] px-3 py-1.5 text-xs font-semibold text-white whitespace-nowrap shrink-0"
                  >
                    Reîncearcă
                  </button>
                </div>
              )}

              {/* Movie Detail Screen */}
              {selectedMovie ? (
                <div>
                  <button
                    type="button"
                    onClick={() => setSelectedMovie(null)}
                    className="mb-5 inline-flex items-center gap-2 text-xs font-medium text-[#A1A1AA] hover:text-white"
                  >
                    <ArrowLeft className="h-4 w-4" />
                    Înapoi la catalog (O)
                  </button>

                  <div className="relative overflow-hidden rounded-lg border border-[#262630] bg-[#16161C] p-6">
                    <div className="flex flex-col gap-6 md:flex-row">
                      <div className="w-[210px] shrink-0">
                        <PosterCard
                          title={selectedMovie.title}
                          year={selectedMovie.year}
                          rating={selectedMovie.rating}
                          posterUrl={selectedMovie.posterUrl}
                          quality={selectedMovie.quality}
                          isFav={favorites.includes(`movie:${selectedMovie.slug}`)}
                          onClick={() => {}}
                          onToggleFav={(e) => {
                            e.stopPropagation();
                            toggleFav(`movie:${selectedMovie.slug}`);
                          }}
                        />
                      </div>

                      <div className="flex-1">
                        <h2 className="font-display text-3xl font-bold text-[#F5F5F7]">
                          {selectedMovie.title}
                        </h2>
                        <div className="mt-2 flex flex-wrap items-center gap-2 text-sm text-[#A1A1AA] tabular-nums">
                          {selectedMovie.rating > 0 && (
                            <span className="font-semibold text-[#F5C518]">★ {selectedMovie.rating.toFixed(1)}</span>
                          )}
                          <span>·</span>
                          <span>{selectedMovie.year}</span>
                          {selectedMovie.duration && (
                            <>
                              <span>·</span>
                              <span>{selectedMovie.duration}</span>
                            </>
                          )}
                          {selectedMovie.quality && (
                            <>
                              <span>·</span>
                              <span>{selectedMovie.quality}</span>
                            </>
                          )}
                          {selectedMovie.hasSubtitle && (
                            <>
                              <span>·</span>
                              <span>Subtitrat RO</span>
                            </>
                          )}
                        </div>

                        {selectedMovie.genres.length > 0 && (
                          <p className="mt-3 text-xs text-[#A1A1AA]">
                            Genuri: <span className="text-[#F5F5F7]">{selectedMovie.genres.join(' · ')}</span>
                          </p>
                        )}
                        {selectedMovie.cast && (
                          <p className="mt-1.5 text-xs text-[#A1A1AA]">
                            Distribuție: <span className="text-[#D4D4D8]">{selectedMovie.cast}</span>
                          </p>
                        )}
                        <p className="mt-4 max-w-2xl text-sm leading-relaxed text-[#D4D4D8]">
                          {selectedMovie.description}
                        </p>

                        <div className="mt-6 flex flex-wrap items-center gap-3">
                          <button
                            type="button"
                            onClick={() =>
                              startPlayback(selectedMovie.title, `${selectedMovie.year} · ${selectedMovie.quality || 'HD'}`, {
                                kind: 'movie',
                                slug: selectedMovie.slug,
                                title: selectedMovie.title,
                                posterUrl: selectedMovie.posterUrl,
                                positionSec: 215,
                                durationSec: 6420,
                                updatedAt: Date.now(),
                              })
                            }
                            className="inline-flex items-center gap-2 rounded bg-[#E50914] px-5 py-2.5 text-sm font-semibold text-white transition-colors hover:bg-[#f6121d]"
                          >
                            <Play className="h-4 w-4 fill-current" />
                            Redă acum
                          </button>
                          <button
                            type="button"
                            onClick={() => toggleFav(`movie:${selectedMovie.slug}`)}
                            className="inline-flex items-center gap-2 rounded border border-[#262630] bg-[#0A0A0D] px-4 py-2.5 text-sm font-medium text-[#F5F5F7] hover:border-[#E50914]"
                          >
                            <Heart
                              className={`h-4 w-4 ${
                                favorites.includes(`movie:${selectedMovie.slug}`) ? 'fill-[#E50914] text-[#E50914]' : ''
                              }`}
                            />
                            {favorites.includes(`movie:${selectedMovie.slug}`) ? 'În Favorite' : 'Adaugă la Favorite'}
                          </button>
                        </div>
                      </div>
                    </div>
                  </div>
                </div>
              ) : selectedSeries ? (
                /* Series Detail Screen */
                <div>
                  <button
                    type="button"
                    onClick={() => setSelectedSeries(null)}
                    className="mb-5 inline-flex items-center gap-2 text-xs font-medium text-[#A1A1AA] hover:text-white"
                  >
                    <ArrowLeft className="h-4 w-4" />
                    Înapoi la seriale (O)
                  </button>

                  <div className="grid grid-cols-1 gap-6 lg:grid-cols-12">
                    <div className="lg:col-span-4">
                      <div className="w-[210px]">
                        <PosterCard
                          title={selectedSeries.title}
                          year={selectedSeries.year}
                          rating={selectedSeries.rating}
                          posterUrl={selectedSeries.posterUrl}
                          quality="SERIAL"
                          isFav={favorites.includes(`series:${selectedSeries.slug}`)}
                          onClick={() => {}}
                          onToggleFav={(e) => {
                            e.stopPropagation();
                            toggleFav(`series:${selectedSeries.slug}`);
                          }}
                        />
                      </div>
                      <h2 className="mt-4 font-display text-2xl font-bold text-[#F5F5F7]">
                        {selectedSeries.title}
                      </h2>
                      <p className="mt-1 text-xs text-[#F5C518] tabular-nums">
                        {selectedSeries.year} · ★ {selectedSeries.rating.toFixed(1)} · {selectedSeries.genres.join(' · ')}
                      </p>
                      <p className="mt-3 text-xs leading-relaxed text-[#A1A1AA]">
                        {selectedSeries.description}
                      </p>
                    </div>

                    <div className="lg:col-span-8">
                      {(() => {
                        const seasons = Array.from(
                          new Set(selectedSeries.episodes.map((e) => e.seasonNumber || 1))
                        ).sort((a, b) => a - b);
                        const activeSeasons = seasons.length ? seasons : [1];
                        const eps = selectedSeries.episodes
                          .filter((e) => (e.seasonNumber || 1) === selectedSeason)
                          .sort((a, b) => a.episodeNumber - b.episodeNumber);

                        return (
                          <>
                            <div className="mb-4 flex flex-wrap gap-2">
                              {activeSeasons.map((sn) => (
                                <button
                                  key={sn}
                                  type="button"
                                  onClick={() => setSelectedSeason(sn)}
                                  className={`rounded px-3.5 py-1.5 text-xs font-semibold transition-colors ${
                                    selectedSeason === sn
                                      ? 'bg-[#E50914] text-white'
                                      : 'border border-[#262630] bg-[#16161C] text-[#A1A1AA] hover:text-white'
                                  }`}
                                >
                                  Sezonul {sn}
                                </button>
                              ))}
                            </div>

                            <div className="space-y-2">
                              {eps.length === 0 ? (
                                <p className="text-sm text-[#A1A1AA]">Nu sunt episoade listate pentru acest sezon.</p>
                              ) : (
                                eps.map((ep) => (
                                  <button
                                    key={ep.id || `${ep.seasonNumber}-${ep.episodeNumber}`}
                                    type="button"
                                    onClick={() =>
                                      startPlayback(
                                        selectedSeries.title,
                                        `S${String(ep.seasonNumber).padStart(2, '0')}E${String(ep.episodeNumber).padStart(2, '0')} — ${ep.title || `Episodul ${ep.episodeNumber}`}`,
                                        {
                                          kind: 'series',
                                          slug: selectedSeries.slug,
                                          title: selectedSeries.title,
                                          posterUrl: selectedSeries.posterUrl,
                                          seasonNumber: ep.seasonNumber,
                                          episodeNumber: ep.episodeNumber,
                                          positionSec: 160,
                                          durationSec: 2700,
                                          updatedAt: Date.now(),
                                        }
                                      )
                                    }
                                    className="flex w-full items-center justify-between rounded border border-[#262630] bg-[#16161C] px-4 py-3 text-left transition-colors hover:border-[#E50914]"
                                  >
                                    <div className="flex items-center gap-3">
                                      <span className="bg-[#0A0A0D] px-2.5 py-1 font-mono text-xs font-semibold text-[#F5F5F7]">
                                        S{String(ep.seasonNumber).padStart(2, '0')}E
                                        {String(ep.episodeNumber).padStart(2, '0')}
                                      </span>
                                      <div>
                                        <div className="text-sm font-semibold text-[#F5F5F7]">
                                          {ep.title || `Episodul ${ep.episodeNumber}`}
                                        </div>
                                        <div className="text-xs text-[#A1A1AA]">
                                          {ep.duration || 'HD'} · Subtitrat RO
                                        </div>
                                      </div>
                                    </div>
                                    <span className="inline-flex items-center gap-1 text-xs font-semibold text-[#E50914]">
                                      <Play className="h-3.5 w-3.5 fill-current" />
                                      Redă
                                    </span>
                                  </button>
                                ))
                              )}
                            </div>
                          </>
                        );
                      })()}
                    </div>
                  </div>
                </div>
              ) : tab === 'home' ? (
                /* Home Tab */
                <div className="space-y-7">
                  {loading && movies.length === 0 ? (
                    <div className="grid grid-cols-6 gap-4">
                      {Array.from({ length: 12 }).map((_, i) => (
                        <div key={i} className="aspect-[2/3] animate-pulse rounded bg-[#16161C]" />
                      ))}
                    </div>
                  ) : (
                    <>
                      {heroMovie && (
                        <div className="relative overflow-hidden rounded-lg border border-[#262630] bg-[#16161C] p-6">
                          {heroMovie.backdropUrl && (
                            <img
                              src={heroMovie.backdropUrl}
                              alt={heroMovie.title}
                              referrerPolicy="no-referrer"
                              className="pointer-events-none absolute inset-0 h-full w-full object-cover opacity-35"
                            />
                          )}
                          <div className="pointer-events-none absolute inset-0 bg-gradient-to-r from-[#0A0A0D] via-[#0A0A0D]/85 to-transparent" />
                          <div className="relative z-10 max-w-xl">
                            <div className="text-xs font-semibold text-[#E50914]">Recomandarea zilei</div>
                            <h2 className="mt-1 font-display text-3xl font-bold text-[#F5F5F7]">
                              {heroMovie.title}
                            </h2>
                            <div className="mt-2 text-xs text-[#A1A1AA] tabular-nums">
                              {heroMovie.rating > 0 && (
                                <span className="font-semibold text-[#F5C518]">
                                  ★ {heroMovie.rating.toFixed(1)} ·{' '}
                                </span>
                              )}
                              {heroMovie.year} · {heroMovie.duration || 'HD'} · {heroMovie.genres.slice(0, 3).join(' · ')}
                            </div>
                            <p className="mt-3 line-clamp-3 text-sm text-[#D4D4D8]">{heroMovie.description}</p>
                            <div className="mt-5 flex items-center gap-3">
                              <button
                                type="button"
                                onClick={() =>
                                  startPlayback(heroMovie.title, `${heroMovie.year} · ${heroMovie.quality || 'HD'}`, {
                                    kind: 'movie',
                                    slug: heroMovie.slug,
                                    title: heroMovie.title,
                                    posterUrl: heroMovie.posterUrl,
                                    positionSec: 180,
                                    durationSec: 6420,
                                    updatedAt: Date.now(),
                                  })
                                }
                                className="inline-flex items-center gap-2 rounded bg-[#E50914] px-4 py-2 text-xs font-semibold text-white hover:bg-[#f6121d]"
                              >
                                <Play className="h-3.5 w-3.5 fill-current" />
                                Redă acum
                              </button>
                              <button
                                type="button"
                                onClick={() => setSelectedMovie(heroMovie)}
                                className="rounded border border-[#262630] bg-[#16161C]/90 px-4 py-2 text-xs font-medium text-[#F5F5F7] hover:border-[#E50914]"
                              >
                                Detalii
                              </button>
                            </div>
                          </div>
                        </div>
                      )}

                      {history.length > 0 && (
                        <section>
                          <h3 className="mb-3 font-display text-base font-semibold text-[#F5F5F7]">
                            Continuă vizionarea
                          </h3>
                          <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                            {history.slice(0, 6).map((h) => (
                              <PosterCard
                                key={`${h.kind}:${h.slug}`}
                                title={h.title}
                                posterUrl={h.posterUrl}
                                quality={h.kind === 'series' ? 'SERIAL' : 'RELUARE'}
                                subtitleLabel={formatTime(h.positionSec)}
                                progress={h.durationSec > 0 ? h.positionSec / h.durationSec : 0.25}
                                isFav={favorites.includes(`${h.kind}:${h.slug}`)}
                                onClick={() =>
                                  startPlayback(h.title, `Reluare ${formatTime(h.positionSec)}`, h)
                                }
                                onToggleFav={(e) => {
                                  e.stopPropagation();
                                  toggleFav(`${h.kind}:${h.slug}`);
                                }}
                              />
                            ))}
                          </div>
                        </section>
                      )}

                      {recentMovies.length > 0 && (
                        <section>
                          <h3 className="mb-3 font-display text-base font-semibold text-[#F5F5F7]">
                            Adăugate recent
                          </h3>
                          <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                            {recentMovies.slice(0, 6).map((m) => (
                              <PosterCard
                                key={m.slug}
                                title={m.title}
                                year={m.year}
                                rating={m.rating}
                                posterUrl={m.posterUrl}
                                quality={m.quality}
                                subtitleLabel={m.hasSubtitle ? 'SUB RO' : undefined}
                                isFav={favorites.includes(`movie:${m.slug}`)}
                                onClick={() => setSelectedMovie(m)}
                                onToggleFav={(e) => {
                                  e.stopPropagation();
                                  toggleFav(`movie:${m.slug}`);
                                }}
                              />
                            ))}
                          </div>
                        </section>
                      )}

                      {topMovies.length > 0 && (
                        <section>
                          <h3 className="mb-3 font-display text-base font-semibold text-[#F5F5F7]">
                            Top filme
                          </h3>
                          <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                            {topMovies.slice(0, 6).map((m) => (
                              <PosterCard
                                key={m.slug}
                                title={m.title}
                                year={m.year}
                                rating={m.rating}
                                posterUrl={m.posterUrl}
                                quality={m.quality}
                                subtitleLabel={m.hasSubtitle ? 'SUB RO' : undefined}
                                isFav={favorites.includes(`movie:${m.slug}`)}
                                onClick={() => setSelectedMovie(m)}
                                onToggleFav={(e) => {
                                  e.stopPropagation();
                                  toggleFav(`movie:${m.slug}`);
                                }}
                              />
                            ))}
                          </div>
                        </section>
                      )}

                      {popularSeries.length > 0 && (
                        <section>
                          <h3 className="mb-3 font-display text-base font-semibold text-[#F5F5F7]">
                            Seriale populare
                          </h3>
                          <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                            {popularSeries.slice(0, 6).map((s) => (
                              <PosterCard
                                key={s.slug}
                                title={s.title}
                                year={s.year}
                                rating={s.rating}
                                posterUrl={s.posterUrl}
                                quality="SERIAL"
                                subtitleLabel={s.episodes.length ? `${s.episodes.length} ep.` : undefined}
                                isFav={favorites.includes(`series:${s.slug}`)}
                                onClick={() => {
                                  setSelectedSeason(s.episodes[0]?.seasonNumber || 1);
                                  setSelectedSeries(s);
                                }}
                                onToggleFav={(e) => {
                                  e.stopPropagation();
                                  toggleFav(`series:${s.slug}`);
                                }}
                              />
                            ))}
                          </div>
                        </section>
                      )}
                    </>
                  )}
                </div>
              ) : tab === 'movies' ? (
                /* Movies Tab — 6 posters per row */
                <div>
                  <h2 className="mb-4 font-display text-xl font-bold text-[#F5F5F7]">
                    Filme ({filteredMovies.length})
                  </h2>
                  <div className="mb-5 flex flex-wrap gap-2">
                    {movieGenres.slice(0, 12).map((g) => (
                      <button
                        key={g}
                        type="button"
                        onClick={() => setMovieGenre(g)}
                        className={`rounded px-3 py-1.5 text-xs font-medium transition-colors ${
                          movieGenre === g
                            ? 'bg-[#E50914] text-white'
                            : 'border border-[#262630] bg-[#16161C] text-[#A1A1AA] hover:text-white'
                        }`}
                      >
                        {g}
                      </button>
                    ))}
                  </div>
                  <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                    {filteredMovies.slice(0, 18).map((m) => (
                      <PosterCard
                        key={m.slug}
                        title={m.title}
                        year={m.year}
                        rating={m.rating}
                        posterUrl={m.posterUrl}
                        quality={m.quality}
                        subtitleLabel={m.hasSubtitle ? 'SUB RO' : undefined}
                        isFav={favorites.includes(`movie:${m.slug}`)}
                        onClick={() => setSelectedMovie(m)}
                        onToggleFav={(e) => {
                          e.stopPropagation();
                          toggleFav(`movie:${m.slug}`);
                        }}
                      />
                    ))}
                  </div>
                </div>
              ) : tab === 'series' ? (
                /* Series Tab — 6 posters per row */
                <div>
                  <h2 className="mb-4 font-display text-xl font-bold text-[#F5F5F7]">
                    Seriale ({filteredSeries.length})
                  </h2>
                  <div className="mb-5 flex flex-wrap gap-2">
                    {seriesGenres.slice(0, 12).map((g) => (
                      <button
                        key={g}
                        type="button"
                        onClick={() => setSeriesGenre(g)}
                        className={`rounded px-3 py-1.5 text-xs font-medium transition-colors ${
                          seriesGenre === g
                            ? 'bg-[#E50914] text-white'
                            : 'border border-[#262630] bg-[#16161C] text-[#A1A1AA] hover:text-white'
                        }`}
                      >
                        {g}
                      </button>
                    ))}
                  </div>
                  <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                    {filteredSeries.slice(0, 18).map((s) => (
                      <PosterCard
                        key={s.slug}
                        title={s.title}
                        year={s.year}
                        rating={s.rating}
                        posterUrl={s.posterUrl}
                        quality="SERIAL"
                        subtitleLabel={s.episodes.length ? `${s.episodes.length} ep.` : undefined}
                        isFav={favorites.includes(`series:${s.slug}`)}
                        onClick={() => {
                          setSelectedSeason(s.episodes[0]?.seasonNumber || 1);
                          setSelectedSeries(s);
                        }}
                        onToggleFav={(e) => {
                          e.stopPropagation();
                          toggleFav(`series:${s.slug}`);
                        }}
                      />
                    ))}
                  </div>
                </div>
              ) : tab === 'search' ? (
                /* Search Tab with On-Screen DualShock 4 Virtual Keyboard */
                <div>
                  <h2 className="mb-4 font-display text-xl font-bold text-[#F5F5F7]">Căutare</h2>
                  <input
                    type="text"
                    value={searchQuery}
                    onChange={(e) => setSearchQuery(e.target.value)}
                    placeholder="Scrie un titlu sau folosește tastatura virtuală DualShock 4..."
                    className="mb-4 w-full rounded border border-[#262630] bg-[#16161C] px-4 py-3 text-sm text-[#F5F5F7] placeholder:text-[#71717A] focus:border-[#E50914] focus:outline-none"
                  />

                  <div className="mb-6 space-y-1.5">
                    {KB_ROWS.map((row, rIdx) => (
                      <div key={rIdx} className="flex flex-wrap gap-1.5">
                        {row.map((key) => (
                          <button
                            key={key}
                            type="button"
                            onClick={() => {
                              if (key === 'SPAȚIU') setSearchQuery((q) => q + ' ');
                              else if (key === 'ȘTERGE') setSearchQuery((q) => q.slice(0, -1));
                              else if (key === 'GOLEȘTE') setSearchQuery('');
                              else setSearchQuery((q) => q + key);
                            }}
                            className="min-w-[44px] rounded border border-[#262630] bg-[#16161C] px-3 py-2 text-xs font-semibold text-[#F5F5F7] transition-colors hover:border-[#E50914] hover:bg-[#E50914]"
                          >
                            {key}
                          </button>
                        ))}
                      </div>
                    ))}
                  </div>

                  <h3 className="mb-3 text-sm font-semibold text-[#A1A1AA]">
                    Rezultate ({searchMatches.length})
                  </h3>
                  <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                    {searchMatches.slice(0, 12).map((r) => (
                      <PosterCard
                        key={`${r.kind}:${r.slug}`}
                        title={r.title}
                        year={r.year}
                        rating={r.rating}
                        posterUrl={r.posterUrl}
                        quality={r.quality}
                        isFav={favorites.includes(`${r.kind}:${r.slug}`)}
                        onClick={() => {
                          if (r.kind === 'movie' && r.rawMovie) setSelectedMovie(r.rawMovie);
                          if (r.kind === 'series' && r.rawSeries) {
                            setSelectedSeason(r.rawSeries.episodes[0]?.seasonNumber || 1);
                            setSelectedSeries(r.rawSeries);
                          }
                        }}
                        onToggleFav={(e) => {
                          e.stopPropagation();
                          toggleFav(`${r.kind}:${r.slug}`);
                        }}
                      />
                    ))}
                  </div>
                </div>
              ) : tab === 'favorites' ? (
                /* Favorites Tab */
                <div>
                  <h2 className="mb-4 font-display text-xl font-bold text-[#F5F5F7]">
                    Favorite ({favorites.length})
                  </h2>
                  {favorites.length === 0 ? (
                    <p className="text-sm text-[#A1A1AA]">
                      Nu ai titluri salvate la Favorite. Apasă pe iconița inimă (sau □ pe PS4) pe orice film ori serial.
                    </p>
                  ) : (
                    <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                      {favorites.map((key) => {
                        const [kind, slug] = key.split(':');
                        const m = kind === 'movie' ? movies.find((x) => x.slug === slug) : null;
                        const s = kind === 'series' ? seriesList.find((x) => x.slug === slug) : null;
                        if (!m && !s) return null;
                        return (
                          <PosterCard
                            key={key}
                            title={m ? m.title : s!.title}
                            year={m ? m.year : s!.year}
                            rating={m ? m.rating : s!.rating}
                            posterUrl={m ? m.posterUrl : s!.posterUrl}
                            quality={m ? m.quality : 'SERIAL'}
                            isFav={true}
                            onClick={() => {
                              if (m) setSelectedMovie(m);
                              if (s) {
                                setSelectedSeason(s.episodes[0]?.seasonNumber || 1);
                                setSelectedSeries(s);
                              }
                            }}
                            onToggleFav={(e) => {
                              e.stopPropagation();
                              toggleFav(key);
                            }}
                          />
                        );
                      })}
                    </div>
                  )}
                </div>
              ) : tab === 'history' ? (
                /* History Tab */
                <div>
                  <h2 className="mb-4 font-display text-xl font-bold text-[#F5F5F7]">
                    Istoric vizionare ({history.length})
                  </h2>
                  {history.length === 0 ? (
                    <p className="text-sm text-[#A1A1AA]">
                      Istoricul este gol. Pornește redarea unui film sau episod pentru a testa reluarea automată.
                    </p>
                  ) : (
                    <div className="grid grid-cols-2 gap-4 sm:grid-cols-3 md:grid-cols-6">
                      {history.map((h) => (
                        <PosterCard
                          key={`${h.kind}:${h.slug}`}
                          title={h.title}
                          posterUrl={h.posterUrl}
                          quality={h.kind === 'series' ? 'SERIAL' : 'RELUARE'}
                          subtitleLabel={formatTime(h.positionSec)}
                          progress={h.durationSec > 0 ? h.positionSec / h.durationSec : 0.25}
                          isFav={favorites.includes(`${h.kind}:${h.slug}`)}
                          onClick={() => startPlayback(h.title, `Reluare ${formatTime(h.positionSec)}`, h)}
                          onToggleFav={(e) => {
                            e.stopPropagation();
                            toggleFav(`${h.kind}:${h.slug}`);
                          }}
                        />
                      ))}
                    </div>
                  )}
                </div>
              ) : (
                /* Settings Tab */
                <div className="max-w-2xl space-y-3">
                  <h2 className="mb-4 font-display text-xl font-bold text-[#F5F5F7]">Setări</h2>

                  <button
                    type="button"
                    onClick={() => setDefaultProxy((v) => !v)}
                    className="flex w-full items-center justify-between rounded border border-[#262630] bg-[#16161C] px-5 py-4 text-left hover:border-[#E50914]"
                  >
                    <div>
                      <div className="text-sm font-semibold text-[#F5F5F7]">Sursă stream implicită</div>
                      <div className="text-xs text-[#A1A1AA]">Direct (cu fallback automat Proxy &gt;8s) sau Proxy HLS</div>
                    </div>
                    <span className="text-xs font-semibold text-[#F5C518]">
                      {defaultProxy ? 'Proxy HLS' : 'Direct (Auto Fallback)'}
                    </span>
                  </button>

                  <button
                    type="button"
                    onClick={() =>
                      setSubtitleSize((s) => (s === 'Mic' ? 'Mediu' : s === 'Mediu' ? 'Mare' : 'Mic'))
                    }
                    className="flex w-full items-center justify-between rounded border border-[#262630] bg-[#16161C] px-5 py-4 text-left hover:border-[#E50914]"
                  >
                    <div>
                      <div className="text-sm font-semibold text-[#F5F5F7]">Mărime subtitrare</div>
                      <div className="text-xs text-[#A1A1AA]">Suport .vtt și .srt cu diacritice românești</div>
                    </div>
                    <span className="text-xs font-semibold text-[#F5C518]">{subtitleSize}</span>
                  </button>

                  <button
                    type="button"
                    onClick={() => setSubtitlesEnabled((v) => !v)}
                    className="flex w-full items-center justify-between rounded border border-[#262630] bg-[#16161C] px-5 py-4 text-left hover:border-[#E50914]"
                  >
                    <div>
                      <div className="text-sm font-semibold text-[#F5F5F7]">Subtitrări românești</div>
                      <div className="text-xs text-[#A1A1AA]">Conversie automată UTF-8 / Windows-1250</div>
                    </div>
                    <span className="text-xs font-semibold text-[#F5C518]">
                      {subtitlesEnabled ? 'Pornit' : 'Oprit'}
                    </span>
                  </button>

                  <div className="pt-3 text-xs text-[#71717A] tabular-nums">
                    ZonaFilme PS4 · v1.0.0 (01.00) · TITLE_ID: ZNFL00001 · Director consolă: /data/zonafilme/
                  </div>
                </div>
              )}
            </main>
          </div>
        )}
      </div>
    </div>
  );
}
