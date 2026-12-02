/* 配件控制權提示列（韌體：src/AccessoryOwner.h、GET/POST /api/accessory-owner）。
 *
 * 只在「主控已連線」或「配件已交給主控」時出現；沒有接主控的日常上課完全看不到。
 *   本板控制、主控在線   「主控已連線，配件目前由本板控制。」［交給主控］
 *   已交給主控           「配件已交給主控…」［收回］；本頁的直接操控變灰
 * 版面沿用 competition_client.js 的做法：sticky 置頂、放進 #competitionStatusHost
 * 或 body 最前面，不蓋住頁面原有的按鈕。
 */
(function () {
  'use strict';
  const errors = {
    host_absent: '主控沒有連線，無法交出。',
    match_active: '雙階段任務進行中，結束後才能收回。',
  };
  const disabledByUs = new Set();
  let state = null, busy = false, notice = '', bar, text, button;

  function build() {
    bar = document.createElement('div');
    bar.id = 'accessoryOwnerBar';
    bar.setAttribute('role', 'status');
    bar.style.cssText = 'position:sticky;top:0;z-index:9998;width:100%;box-sizing:border-box;' +
      'padding:8px 12px;color:#fff;font:15px sans-serif;display:none;flex-wrap:wrap;gap:8px 12px;' +
      'align-items:center;justify-content:space-between';
    text = document.createElement('span');
    text.style.cssText = 'flex:1 1 180px;min-width:0;overflow-wrap:anywhere';
    button = document.createElement('button');
    button.type = 'button';
    button.onclick = toggle;
    bar.append(text, button);
    (document.getElementById('competitionStatusHost') || document.body).prepend(bar);
  }

  function setDisabled(el, value) {
    if (value && !el.disabled) { el.disabled = true; disabledByUs.add(el); }
    if (!value && disabledByUs.has(el)) { el.disabled = false; disabledByUs.delete(el); }
  }

  // 只鎖會直接驅動輸出的頁面元件；韌體也會拒絕這些指令，這裡是讓學生一眼看懂。
  function lockDirectControls(locked) {
    for (const id of ['sysid_btn','tune-apply','tune-save']) {
      const control = document.getElementById(id);
      if (control) setDisabled(control, locked);
    }
    if (/\/joy(?:\.html)?$/.test(location.pathname)) {
      document.querySelectorAll('input[type="range"],select').forEach(el => setDisabled(el, locked));
      document.querySelectorAll('.joystick-section').forEach(el => { el.style.opacity = locked ? '.5' : ''; });
    }
  }

  function render() {
    if (!bar) build();
    const hostOwns = !!state && state.supported && state.owner === 'host';
    const offer = !!state && state.supported && !hostOwns && state.host_present;
    lockDirectControls(hostOwns);
    if (!hostOwns && !offer) {
      bar.style.display = 'none';
      return;
    }
    bar.style.display = 'flex';
    bar.style.background = hostOwns ? '#7a4b00' : '#1f3b5a';
    text.textContent = notice || (hostOwns
      ? '配件已交給主控，Blockly 板 Wi-Fi 將關閉。要再編輯，請在主控面板按「交還 Blockly 板」。'
      : '主控已連線。請先將積木儲存到 ESP32，交給主控後 Blockly 板 Wi-Fi 將關閉。');
    button.textContent = hostOwns ? (state.match ? '任務進行中' : '收回') : '交給主控';
    button.disabled = busy || (hostOwns && state.match);
  }

  async function refresh() {
    try {
      const r = await fetch('/api/accessory-owner', { cache: 'no-store' });
      if (r.status === 404) state = null;
      else if (r.ok) state = await r.json();
    } catch (_) { /* 連線短暫中斷，下次再讀 */ }
    render();
  }

  async function toggle() {
    if (busy || !state) return;
    const toHost = state.owner !== 'host';
    busy = true; notice = ''; render();
    try {
      const r = await fetch('/api/accessory-owner', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ owner: toHost ? 'host' : 'local' }),
      });
      const d = await r.json().catch(() => ({}));
      if (!r.ok) notice = errors[d.error] || '切換失敗，請再試一次。';
    } catch (_) {
      notice = 'Blockly 連線已中斷，請在主控面板確認配件狀態。';
    }
    busy = false;
    render();
    const shown = notice;
    setTimeout(refresh, 300); // 板子在主迴圈切換，稍後讀回結果
    if (shown) setTimeout(() => { if (notice === shown) { notice = ''; render(); } }, 4000);
  }

  function start() { build(); refresh(); setInterval(refresh, 1500); }
  if (document.body) start(); else document.addEventListener('DOMContentLoaded', start);
})();
