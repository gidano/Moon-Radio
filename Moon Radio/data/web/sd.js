(() => {
    const labels = {
        hu: {radio:'📻 Rádió', sd:'▣ SD-kártya', back:'↑ Szülőkönyvtár', refresh:'↻ Újraolvasás', more:'További fájlok', empty:'Nincs zenei fájl vagy könyvtár.', error:'Az SD-kártya nem olvasható. Ellenőrizd a kártyát, majd próbáld újra.', playError:'A fájl nem játszható le.', loading:'SD beolvasása…', search:'🔍 SD-fájlok keresése…'},
        en: {radio:'📻 Radio', sd:'▣ SD card', back:'↑ Parent folder', refresh:'↻ Refresh', more:'More files', empty:'No music files or folders.', error:'Cannot read the SD card. Check the card and try again.', playError:'Cannot play this file.', loading:'Reading SD…', search:'🔍 Search SD files…'},
        de: {radio:'📻 Radio', sd:'▣ SD-Karte', back:'↑ Übergeordneter Ordner', refresh:'↻ Aktualisieren', more:'Weitere Dateien', empty:'Keine Musikdateien oder Ordner.', error:'SD-Karte nicht lesbar. Karte prüfen und erneut versuchen.', playError:'Datei kann nicht abgespielt werden.', loading:'SD wird gelesen…', search:'🔍 SD-Dateien suchen…'},
        pl: {radio:'📻 Radio', sd:'▣ Karta SD', back:'↑ Folder nadrzędny', refresh:'↻ Odśwież', more:'Więcej plików', empty:'Brak plików muzycznych lub folderów.', error:'Nie można odczytać karty SD. Sprawdź kartę i spróbuj ponownie.', playError:'Nie można odtworzyć pliku.', loading:'Odczyt SD…', search:'🔍 Szukaj plików SD…'}
    };
    const managerLabels = {
        hu: {manage:'📂 SD fájlkezelő', close:'← Vissza a lejátszáshoz', create:'＋ Új mappa', upload:'⬆ Fájlok feltöltése', stop:'■ SD-lejátszás leállítása', stopAsk:'Leállítod az SD-lejátszást a fájlkezeléshez?', copy:'Másolás', paste:'Beillesztés ide', download:'Letöltés', remove:'Törlés', more:'További fájlok', empty:'Ez a mappa üres.', folderName:'Új mappa neve:', targetName:'Másolat neve:', deleteFile:'Törlöd ezt a fájlt?', deleteFolder:'Törlöd ezt a mappát és a teljes tartalmát? Ez nem vonható vissza.', invalid:'Érvénytelen név.', busy:'Állítsd le az SD-lejátszást, illetve várd meg a folyamatban lévő műveletet.', exists:'Már létezik ilyen nevű fájl vagy mappa; nem írtuk felül.', partial:'A törlés megszakadt: egyes elemek már törlődhettek. Frissíts és ellenőrizd a mappát.', failed:'A művelet nem sikerült. Ellenőrizd a kártyát, a helyet és a kapcsolatot.', copied:'Másolás kész.', uploaded:'Feltöltés kész.', uploading:'Feltöltés', copying:'Másolás', selected:'Másolandó', load:'Mappa olvasása…'},
        en: {manage:'📂 SD file manager', close:'← Back to playback', create:'＋ New folder', upload:'⬆ Upload files', stop:'■ Stop SD playback', stopAsk:'Stop SD playback for file management?', copy:'Copy', paste:'Paste here', download:'Download', remove:'Delete', more:'More files', empty:'This folder is empty.', folderName:'New folder name:', targetName:'Copy name:', deleteFile:'Delete this file?', deleteFolder:'Delete this folder and everything in it? This cannot be undone.', invalid:'Invalid name.', busy:'Stop SD playback and wait for any transfer to finish.', exists:'A file or folder with that name already exists; it was not overwritten.', partial:'Deletion was interrupted; some items may already be gone. Refresh and check.', failed:'Operation failed. Check the card, free space, and connection.', copied:'Copy complete.', uploaded:'Upload complete.', uploading:'Uploading', copying:'Copying', selected:'Copying', load:'Reading folder…'},
        de: {manage:'📂 SD-Dateiverwaltung', close:'← Zur Wiedergabe', create:'＋ Neuer Ordner', upload:'⬆ Dateien hochladen', stop:'■ SD-Wiedergabe stoppen', stopAsk:'SD-Wiedergabe für die Dateiverwaltung stoppen?', copy:'Kopieren', paste:'Hier einfügen', download:'Herunterladen', remove:'Löschen', more:'Weitere Dateien', empty:'Dieser Ordner ist leer.', folderName:'Name des neuen Ordners:', targetName:'Name der Kopie:', deleteFile:'Diese Datei löschen?', deleteFolder:'Diesen Ordner und den gesamten Inhalt löschen? Dies kann nicht rückgängig gemacht werden.', invalid:'Ungültiger Name.', busy:'SD-Wiedergabe stoppen und laufende Übertragungen abwarten.', exists:'Eine Datei oder ein Ordner mit diesem Namen existiert bereits und wurde nicht überschrieben.', partial:'Löschen unterbrochen; einige Elemente wurden möglicherweise bereits gelöscht. Bitte prüfen.', failed:'Aktion fehlgeschlagen. Karte, Speicherplatz und Verbindung prüfen.', copied:'Kopieren abgeschlossen.', uploaded:'Hochladen abgeschlossen.', uploading:'Hochladen', copying:'Kopieren', selected:'Ausgewählt', load:'Ordner wird gelesen…'},
        pl: {manage:'📂 Menedżer plików SD', close:'← Wróć do odtwarzania', create:'＋ Nowy folder', upload:'⬆ Prześlij pliki', stop:'■ Zatrzymaj odtwarzanie SD', stopAsk:'Zatrzymać odtwarzanie SD, aby zarządzać plikami?', copy:'Kopiuj', paste:'Wklej tutaj', download:'Pobierz', remove:'Usuń', more:'Więcej plików', empty:'Ten folder jest pusty.', folderName:'Nazwa nowego folderu:', targetName:'Nazwa kopii:', deleteFile:'Usunąć ten plik?', deleteFolder:'Usunąć ten folder i całą jego zawartość? Tej operacji nie można cofnąć.', invalid:'Nieprawidłowa nazwa.', busy:'Zatrzymaj odtwarzanie SD i poczekaj na zakończenie operacji.', exists:'Plik lub folder o tej nazwie już istnieje; nie został nadpisany.', partial:'Usuwanie przerwano; część plików mogła zostać usunięta. Odśwież i sprawdź.', failed:'Operacja nie powiodła się. Sprawdź kartę, miejsce i połączenie.', copied:'Kopiowanie zakończone.', uploaded:'Przesyłanie zakończone.', uploading:'Przesyłanie', copying:'Kopiowanie', selected:'Wybrano', load:'Odczyt folderu…'}
    };
    const t = labels[document.documentElement.lang] || labels.en;
    const m = managerLabels[document.documentElement.lang] || managerLabels.en;
    const main = !!document.getElementById('list');
    const bar = document.createElement('div');
    bar.style.cssText = 'display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;max-width:520px;margin:12px auto';
    const controlStyle = 'width:auto;height:auto;min-height:42px;min-width:0;padding:8px;font-size:clamp(14px,3.8vw,20px);font-family:inherit;line-height:normal;white-space:nowrap;border-radius:12px;box-sizing:border-box;flex:0 0 auto';
    const button = (text, action) => {
        const element = document.createElement('button');
        element.type = 'button';
        element.textContent = text;
        element.className = 'control-btn';
        element.style.cssText = controlStyle;
        element.onclick = action;
        return element;
    };
    const heading = document.querySelector('h1');
    if (!heading) return;
    heading.after(bar);
    let mode, directory = '/', entries = [], more = false, nextOffset = 0, generation = 0, currentPath = '';
    let managing = false, managerPath = '/', managerEntries = [], managerMore = false, managerOffset = 0, managerGeneration = 0, managerCopy = '', managerBusy = false;
    const radio = button(t.radio, () => choose('radio'));
    const sd = button(t.sd, () => choose('sd'));
    const dlna = document.createElement('a');
    dlna.href = '/dlna'; dlna.textContent = 'DLNA'; dlna.className = 'control-btn';
    dlna.style.cssText = 'width:auto;height:auto;min-height:42px;min-width:0;padding:8px;font-size:clamp(14px,3.8vw,20px);white-space:nowrap;border-radius:12px;display:inline-flex;align-items:center;justify-content:center;box-sizing:border-box;text-decoration:none;color:inherit';
    bar.append(radio, sd, dlna);
    const browser = document.createElement('div');
    browser.hidden = true;
    if (main) document.getElementById('list').before(browser);
    const managerHost = document.createElement('div');
    managerHost.hidden = true;
    if (main) document.getElementById('list').before(managerHost);
    const dlnaHost = document.createElement('div');
    dlnaHost.hidden = true;
    if (main) document.getElementById('list').before(dlnaHost);
    let dlnaComponent = null;
    const search = document.getElementById('search');
    const searchPlaceholder = search?.placeholder;
    const addForm = document.getElementById('newName')?.parentElement;
    const trackLabel = document.querySelector('.pc-stream-label');
    const originalTrackLabel = trackLabel?.textContent;
    async function mountDlna() {
        const request = generation;
        try {
            const response = await fetch('/dlna', {cache:'no-store'});
            if (!response.ok) throw new Error('DLNA page unavailable');
            const html = await response.text();
            if (mode !== 'dlna' || request !== generation) return;
            const template = new DOMParser().parseFromString(html, 'text/html').getElementById('dlna-browser');
            if (!template || !window.mountDlnaBrowser) throw new Error('DLNA browser unavailable');
            dlnaHost.replaceChildren(document.importNode(template, true));
            dlnaComponent = window.mountDlnaBrowser(dlnaHost.firstElementChild, true);
        } catch (_) {
            if (mode === 'dlna' && request === generation) message(t.playError);
        }
    }
    const message = text => { if (main) document.getElementById('status').textContent = text; else alert(text); };
    async function post(url, fields) {
        const response = await fetch(url, {method:'POST', body:new URLSearchParams(fields)});
        if (!response.ok) throw new Error('Request failed');
    }
    async function choose(source) {
        radio.disabled = sd.disabled = true;
        try {
            await post('/api/source', {source});
            if (!main) { location.href = '/'; return; }
            const response = await fetch('/api/status', {cache:'no-store'});
            if (!response.ok) throw new Error('Status failed');
            const state = await response.json();
            const previousMode = mode;
            window.updateSdState(state);
            if (source === 'sd' && previousMode === 'sd') await load(directory, false);
            window.fetchStatus?.();
        } catch (_) { message(t.error); }
        finally { radio.disabled = sd.disabled = false; }
    }
    function updateManagerVisibility() {
        if (!main) return;
        const visible = mode === 'sd' && managing;
        managerHost.hidden = !visible;
        browser.hidden = mode !== 'sd' || visible;
        document.getElementById('list').hidden = mode === 'dlna' || visible;
        if (search) search.hidden = mode === 'dlna' || visible;
    }
    const childPath = (dir, name) => (dir === '/' ? '' : dir) + '/' + name;
    const validName = name => !!name && name !== '.' && name !== '..' && !/[. ]$/.test(name) && !/[\\/<>:"|?*\x00-\x1f]/.test(name) && !name.startsWith('.moon-sd-');
    const managerError = code => code === 'busy' ? m.busy : code === 'exists' ? m.exists : code === 'partial delete' ? m.partial : m.failed;
    async function managerPost(url, fields) {
        const response = await fetch(url, {method:'POST', body:new URLSearchParams(fields)});
        const data = await response.json().catch(() => ({}));
        if (!response.ok) throw new Error(data.error || 'failed');
        return data;
    }
    async function loadManager(path, append = false) {
        const request = ++managerGeneration;
        message(m.load);
        try {
            const response = await fetch('/api/sd/files?' + new URLSearchParams({path, offset:append ? managerOffset : 0}), {cache:'no-store'});
            if (!response.ok) throw new Error('failed');
            const data = await response.json();
            if (request !== managerGeneration || !managing || mode !== 'sd') return;
            managerPath = data.path;
            managerEntries = append ? managerEntries.concat(data.entries) : data.entries;
            managerMore = data.more; managerOffset = data.nextOffset;
            message(''); renderManager();
        } catch (_) { if (request === managerGeneration) message(m.failed); }
    }
    function uploadFile(file, target) {
        return new Promise((resolve, reject) => {
            const xhr = new XMLHttpRequest();
            xhr.open('POST', '/api/sd/upload?' + new URLSearchParams({path:target}));
            xhr.upload.onprogress = event => {
                const percent = event.lengthComputable ? ' · ' + Math.round(event.loaded * 100 / event.total) + '%' : '';
                message(m.uploading + ': ' + file.name + percent);
            };
            xhr.onload = () => {
                if (xhr.status >= 200 && xhr.status < 300) return resolve();
                let code = 'failed'; try { code = JSON.parse(xhr.responseText).error || code; } catch (_) {}
                reject(new Error(code));
            };
            xhr.onerror = xhr.onabort = () => reject(new Error('failed'));
            const data = new FormData(); data.append('file', file, file.name); xhr.send(data);
        });
    }
    async function uploadFiles(files) {
        if (!files.length || managerBusy) return;
        if (currentPath) { message(m.busy); return; }
        managerBusy = true; renderManager();
        try {
            for (const file of files) {
                if (!validName(file.name)) throw new Error('invalid');
                await uploadFile(file, childPath(managerPath, file.name));
            }
            await loadManager(managerPath); message(m.uploaded);
        } catch (error) {
            await loadManager(managerPath);
            message(error.message === 'invalid' ? m.invalid : managerError(error.message));
        } finally { managerBusy = false; renderManager(); }
    }
    async function pasteManagerFile() {
        if (!managerCopy || managerBusy) return;
        const name = prompt(m.targetName, managerCopy.slice(managerCopy.lastIndexOf('/') + 1));
        if (name === null) return;
        if (!validName(name)) { message(m.invalid); return; }
        managerBusy = true; renderManager();
        try {
            await managerPost('/api/sd/copy', {source:managerCopy, destination:childPath(managerPath, name)});
            for (;;) {
                const response = await fetch('/api/sd/copy/status', {cache:'no-store'});
                if (!response.ok) throw new Error('failed');
                const state = await response.json();
                if (state.error) throw new Error(state.error);
                message(m.copying + (state.total ? ' · ' + Math.round(state.bytes * 100 / state.total) + '%' : '…'));
                if (!state.busy) { if (!state.complete) throw new Error('failed'); break; }
                await new Promise(resolve => setTimeout(resolve, 350));
            }
            managerCopy = ''; await loadManager(managerPath); message(m.copied);
        } catch (error) { message(managerError(error.message)); }
        finally { managerBusy = false; renderManager(); }
    }
    function renderManager() {
        if (!managing || mode !== 'sd') return;
        managerHost.replaceChildren();
        const controls = document.createElement('div');
        controls.style.cssText = 'display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin:12px 0';
        const add = (text, fn) => { const b = button(text, fn); b.disabled = managerBusy; controls.append(b); return b; };
        add(m.close, () => { managing = false; ++managerGeneration; updateManagerVisibility(); render(); });
        add(t.back, () => loadManager(managerPath.slice(0, managerPath.lastIndexOf('/')) || '/'));
        add(t.refresh, () => loadManager(managerPath));
        add(m.create, async () => {
            const name = prompt(m.folderName); if (name === null) return;
            if (!validName(name)) { message(m.invalid); return; }
            try { await managerPost('/api/sd/mkdir', {path:childPath(managerPath, name)}); await loadManager(managerPath); }
            catch (error) { message(managerError(error.message)); }
        });
        const fileInput = document.createElement('input');
        fileInput.type = 'file'; fileInput.multiple = true; fileInput.hidden = true;
        fileInput.onchange = () => uploadFiles(Array.from(fileInput.files));
        add(m.upload, () => { if (currentPath) message(m.busy); else fileInput.click(); }); controls.append(fileInput);
        if (currentPath) add(m.stop, async () => {
            if (!confirm(m.stopAsk)) return;
            try { await managerPost('/api/sd/manage/stop', {}); currentPath = ''; window.fetchStatus?.(); renderManager(); }
            catch (error) { message(managerError(error.message)); }
        });
        if (managerCopy) add(m.paste, pasteManagerFile);
        const path = document.createElement('div'); path.textContent = '▣ ' + managerPath; path.style.overflowWrap = 'anywhere';
        managerHost.append(controls, path);
        if (currentPath) { const warning = document.createElement('div'); warning.textContent = m.busy; warning.className = 'hint'; managerHost.append(warning); }
        if (managerCopy) { const info = document.createElement('div'); info.textContent = m.selected + ': ' + managerCopy; info.style.overflowWrap = 'anywhere'; managerHost.append(info); }
        const list = document.createElement('div');
        list.style.cssText = 'display:grid;gap:8px;margin-top:12px';
        for (const entry of managerEntries) {
            const row = document.createElement('div');
            row.style.cssText = 'display:flex;gap:6px;flex-wrap:wrap;align-items:center;border:1px solid #334155;border-radius:10px;padding:8px';
            const name = document.createElement(entry.directory ? 'button' : 'span');
            name.textContent = (entry.directory ? '📁 ' : '📄 ') + entry.name;
            name.style.cssText = 'flex:1 1 180px;min-width:0;overflow-wrap:anywhere;text-align:left';
            if (entry.directory) { name.type = 'button'; name.className = 'control-btn'; name.disabled = managerBusy; name.onclick = () => loadManager(entry.path); }
            row.append(name);
            if (!entry.directory) {
                const copy = button(m.copy, () => { managerCopy = entry.path; renderManager(); }); copy.disabled = managerBusy; row.append(copy);
                const link = document.createElement('a'); link.textContent = m.download; link.href = '/api/sd/download?' + new URLSearchParams({path:entry.path});
                link.download = entry.name; link.className = 'control-btn';
                link.style.cssText = controlStyle + ';display:inline-flex;align-items:center;justify-content:center;text-decoration:none;color:inherit';
                if (managerBusy || currentPath) link.onclick = event => { event.preventDefault(); message(m.busy); };
                row.append(link);
            }
            const remove = button(m.remove, async () => {
                if (!confirm((entry.directory ? m.deleteFolder : m.deleteFile) + '\n' + entry.path)) return;
                try { await managerPost('/api/sd/delete', {path:entry.path}); if (managerCopy === entry.path || managerCopy.startsWith(entry.path + '/')) managerCopy = ''; await loadManager(managerPath); }
                catch (error) { if (error.message === 'partial delete') await loadManager(managerPath); message(managerError(error.message)); }
            });
            remove.disabled = managerBusy; row.append(remove); list.append(row);
        }
        if (!managerEntries.length) { const empty = document.createElement('div'); empty.textContent = m.empty; list.append(empty); }
        managerHost.append(list);
        if (managerMore) { const moreButton = button(m.more, () => loadManager(managerPath, true)); moreButton.disabled = managerBusy; managerHost.append(moreButton); }
    }

    function render() {
        if (mode !== 'sd' || managing) return;
        browser.replaceChildren();
        const controls = document.createElement('div');
        controls.style.cssText = 'display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin:12px 0';
        const path = document.createElement('span');
        path.textContent = '▣ ' + directory;
        path.style.overflowWrap = 'anywhere';
        controls.append(button(t.back, () => load(directory.slice(0, directory.lastIndexOf('/')) || '/')), button(t.refresh, () => load(directory)), button(m.manage, () => { managing = true; managerPath = directory; updateManagerVisibility(); loadManager(managerPath); }), path);
        browser.append(controls);
        const list = document.getElementById('list');
        list.replaceChildren();
        const query = (search?.value || '').toLocaleLowerCase();
        entries.filter(e => e.name.toLocaleLowerCase().includes(query))
            .sort((a,b) => Number(b.directory)-Number(a.directory) || (a.name < b.name ? -1 : a.name > b.name ? 1 : 0))
            .forEach(entry => {
                const row = button((entry.directory ? '📁 ' : '♪ ') + entry.name, async () => {
                    if (entry.directory) return load(entry.path);
                    row.disabled = true;
                    try {
                        await post('/api/sd/play', {path:entry.path});
                        currentPath = entry.path;
                        render();
                        window.fetchStatus?.();
                    } catch (_) { message(t.playError); }
                    finally { row.disabled = false; }
                });
                row.className = 'station-btn';
                row.style.cssText = 'width:100%;text-align:left;overflow-wrap:anywhere';
                row.classList.toggle('active', entry.path === currentPath);
                list.append(row);
            });
        if (!entries.length) message(t.empty);
        if (more) browser.append(button(t.more, () => load(directory, true)));
    }
    async function load(path, append = false) {
        const request = ++generation;
        message(t.loading);
        try {
            const response = await fetch('/api/sd/list?' + new URLSearchParams({path, offset:append ? nextOffset : 0}), {cache:'no-store'});
            if (!response.ok) throw new Error('SD unavailable');
            const data = await response.json();
            if (request !== generation || mode !== 'sd') return;
            directory = data.path;
            entries = append ? entries.concat(data.entries) : data.entries;
            more = data.more;
            nextOffset = data.nextOffset;
            message(t.sd + ' · ' + entries.length + (more ? '+' : ''));
            render();
        } catch (_) { if (request === generation && mode === 'sd') message(t.error); }
    }
    window.updateSdState = state => {
        const changed = mode !== state.source;
        mode = state.source || 'radio';
        window.moonSdMode = mode === 'sd';
        window.moonDlnaMode = mode === 'dlna';
        radio.setAttribute('aria-pressed', String(mode === 'radio'));
        sd.setAttribute('aria-pressed', String(mode === 'sd'));
        if (mode === 'dlna') dlna.setAttribute('aria-current','page'); else dlna.removeAttribute('aria-current');
        radio.style.outline = mode === 'radio' ? '2px solid #7fd' : '';
        sd.style.outline = mode === 'sd' ? '2px solid #7fd' : '';
        dlna.style.outline = mode === 'dlna' ? '2px solid #7fd' : '';
        if (!main) return;
        updateManagerVisibility();
        dlnaHost.hidden = mode !== 'dlna';
        document.getElementById('list').hidden = mode === 'dlna' || (mode === 'sd' && managing);
        document.getElementById('status').hidden = mode === 'dlna';
        if (search) search.hidden = mode === 'dlna' || (mode === 'sd' && managing);
        if (trackLabel) trackLabel.textContent = mode === 'dlna' ? 'DLNA' : mode === 'sd' ? 'SD' : originalTrackLabel;
        if (addForm) addForm.style.display = mode !== 'radio' ? 'none' : '';
        if (search) search.placeholder = mode === 'sd' ? t.search : searchPlaceholder;
        const trackChanged = currentPath !== state.url;
        currentPath = state.url || '';
        if (changed) {
            ++generation;
            dlnaComponent?.destroy(); dlnaComponent = null;
            dlnaHost.replaceChildren();
            if (search) search.value = '';
            if (mode === 'sd') {
                managing = false; updateManagerVisibility();
                document.getElementById('list').replaceChildren();
                load('/');
            } else if (mode === 'dlna') mountDlna();
            else window.fetchStations?.();
        } else if (mode === 'sd' && trackChanged) render();
    };
    if (search) search.addEventListener('input', () => { if (mode === 'sd') render(); });
    fetch('/api/status', {cache:'no-store'}).then(r => r.json()).then(window.updateSdState).catch(() => {});
})();

