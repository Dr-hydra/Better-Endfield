import { useEffect, useRef, useState } from 'preact/hooks';
import notices from '../shared/announcements.json';
import type { Language } from './messages';

export function Announcements({ lang }: { lang: Language }) {
  const t = (zh: string, en: string) => lang === 'zh' ? zh : en || zh;
  const [page, setPage] = useState(0);
  const [paused, setPaused] = useState(() => matchMedia('(prefers-reduced-motion: reduce)').matches);
  const [hover, setHover] = useState(false);
  const [focus, setFocus] = useState(false);
  const touch = useRef<[number, number] | null>(null);
  const count = notices.length;
  const move = (delta: number) => setPage(current => (current + count + delta) % count);
  useEffect(() => {
    if (count < 2 || paused || hover || focus) return;
    const timer = setInterval(() => { if (!document.hidden) move(1); }, 8000);
    return () => clearInterval(timer);
  }, [count, paused, hover, focus, page]);
  if (!count) return null;
  const pauseLabel = paused ? t('播放公告', 'Play announcements') : t('暂停公告', 'Pause announcements');
  return <section class="announcements" aria-label={t('工坊公告', 'Workshop announcements')} aria-roledescription={t('轮播', 'carousel')}
    onMouseEnter={() => setHover(true)} onMouseLeave={() => setHover(false)}
    onFocusIn={() => setFocus(true)} onFocusOut={() => setFocus(false)}
    onKeyDown={e => { if (e.key === 'ArrowLeft') move(-1); if (e.key === 'ArrowRight') move(1); }}
    onTouchStart={e => { touch.current = [e.touches[0].clientX, e.touches[0].clientY]; }}
    onTouchEnd={e => {
      if (!touch.current) return;
      const x = touch.current[0] - e.changedTouches[0].clientX;
      const y = touch.current[1] - e.changedTouches[0].clientY;
      if (Math.abs(x) > 42 && Math.abs(x) > Math.abs(y)) move(x > 0 ? 1 : -1);
      touch.current = null;
    }}>
    <div class="notice-header">
      <span class="eyebrow">WORKSHOP / {t('工坊公告', 'NEWS')}</span>
      {count > 1 && <div class="notice-controls">
        <button aria-label={t('上一条公告', 'Previous announcement')} onClick={() => move(-1)}>‹</button>
        <span>{String(page + 1).padStart(2, '0')} / {String(count).padStart(2, '0')}</span>
        <button aria-label={t('下一条公告', 'Next announcement')} onClick={() => move(1)}>›</button>
        <button class="notice-play" aria-label={pauseLabel} title={pauseLabel} onClick={() => setPaused(!paused)}>{paused ? '▶' : 'Ⅱ'}</button>
      </div>}
    </div>
    <div class="notice-track" style={{ transform: 'translateX(-' + page * 100 + '%)' }} aria-live={paused || hover || focus ? 'polite' : 'off'}>
      {notices.map((item, i) => <article key={i} aria-hidden={i !== page}>
        <h1>{t(item.title, item.titleEn)}</h1><p>{t(item.body, item.bodyEn)}</p>
        <div class="notice-actions">
          {item.href === '#catalog' ? <button class="button primary" tabIndex={page === i ? 0 : -1} onClick={() => document.getElementById('catalog')?.scrollIntoView()}>{t(item.action, item.actionEn)} ↓</button>
            : item.href?.startsWith('https://') && <a class="button primary" tabIndex={page === i ? 0 : -1} href={item.href} target="_blank" rel="noopener noreferrer">{t(item.action, item.actionEn)} ↗</a>}
          <a href="#/publish" tabIndex={page === i ? 0 : -1}>{t('发布作品', 'Publish')} ＋</a>
        </div>
      </article>)}
    </div>
    {count > 1 && <div class="notice-dots">{notices.map((item, i) => <button key={i} aria-label={t(item.title, item.titleEn)} aria-current={i === page} onClick={() => setPage(i)} />)}</div>}
  </section>;
}
