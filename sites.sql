BEGIN;
CREATE TABLE IF NOT EXISTS sites(url TEXT PRIMARY KEY, title TEXT NOT NULL, visited INTEGER DEFAULT 0);
INSERT OR IGNORE INTO sites(url,title) VALUES
('https://www.zoomit.ir/','Zoomit | زومیت، اخبار فناوری'),
('https://www.zoomit.ir/mobile/','Zoomit | موبایل و تبلت'),
('https://www.zoomit.ir/product/','Zoomit | قیمت و مشخصات محصولات'),
('https://www.zoomit.ir/scientific/','Zoomit | علم و دانش'),
('https://www.zoomg.ir/','Zoomg | زومجی'),
('https://digiato.com/','Digiato | دیجیاتو'),
('https://www.digikala.com/','Digikala | دیجی‌کالا'),
('https://www.aparat.com/','Aparat | آپارات'),
('https://github.com/','GitHub'),
('https://developer.mozilla.org/','MDN Web Docs'),
('https://www.mozilla.org/firefox/','Firefox Browser'),
('https://www.wikipedia.org/','Wikipedia'),
('https://stackoverflow.com/','Stack Overflow'),
('https://www.youtube.com/','YouTube'),
('https://www.google.com/','Google'),
('https://www.google.com/maps/','Google Maps'),
('https://translate.google.com/','Google Translate'),
('https://www.python.org/','Python'),
('https://www.reddit.com/','Reddit'),
('https://news.ycombinator.com/','Hacker News');
PRAGMA user_version=1;
COMMIT;
