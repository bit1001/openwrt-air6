'use strict';
'require view';
'require rpc';
'require ui';
'require air6modem.common_v2 as common';

const listSms = rpc.declare({ object: 'luci.air6modem', method: 'list_sms', expect: {} });
const getSmsJob = rpc.declare({ object: 'luci.air6modem', method: 'get_sms_job', expect: {} });
const getSmsc = rpc.declare({ object: 'luci.air6modem', method: 'get_smsc', expect: {} });
const sendSms = rpc.declare({ object: 'luci.air6modem', method: 'send_sms', params: [ 'number', 'text' ] });
const deleteSms = rpc.declare({ object: 'luci.air6modem', method: 'delete_sms', params: [ 'indexes' ] });
const setSmsc = rpc.declare({ object: 'luci.air6modem', method: 'set_smsc', params: [ 'number' ] });

/* atcid 用 UCS2 返回：每 4 个十六进制字符一个码位 */
function decodeUcs2(hex) {
	if (!hex) return '';
	if (!/^[0-9A-Fa-f]+$/.test(hex) || hex.length < 4) return hex;
	let out = '';
	for (let i = 0; i + 4 <= hex.length; i += 4)
		out += String.fromCharCode(parseInt(hex.slice(i, i + 4), 16));
	return out;
}

function stateText(state) {
	const map = {
		'REC UNREAD': _('未读'), 'REC READ': _('已读'),
		'STO SENT': _('已发送'), 'STO UNSENT': _('待发送'),
		'ALL': _('全部')
	};
	return map[String(state || '').toUpperCase()] || state || '-';
}

/* +CMGL: <idx>,"<stat>","<sender>","<alpha>","<time>" \r\n <UCS2 hex> */
function parseMessages(raw) {
	const re = /\+CMGL:\s*(\d+),"([^"]*)","([^"]*)","[^"]*","([^"]*)"\s*\r?\n([0-9A-Fa-f]+)/g;
	const records = [];
	let m;
	while ((m = re.exec(raw || '')) !== null) {
		let hex = m[5];
		let part8 = hex.match(/^050003([0-9A-F]{2})([0-9A-F]{2})([0-9A-F]{2})/i);
		let part16 = hex.match(/^060804([0-9A-F]{4})([0-9A-F]{2})([0-9A-F]{2})/i);
		let part = part16 || part8;
		let rec = {
			index: +m[1], state: m[2], sender: m[3], time: m[4],
			text: '', ref: '', total: 1, part: 1
		};
		if (part) {
			rec.ref = part[1].toUpperCase();
			rec.total = parseInt(part[2], 16);
			rec.part = parseInt(part[3], 16);
			hex = hex.slice(part16 ? 14 : 12);
		}
		rec.text = decodeUcs2(hex);
		records.push(rec);
	}
	return records;
}

/* 把同一条长短信的多个分片拼起来（旧文本模式兼容兜底） */
function groupMessages(records) {
	const groups = {};
	for (let rec of records) {
		let key = rec.ref ? `${rec.sender}|${rec.ref}|${rec.total}` : `idx:${rec.index}`;
		(groups[key] = groups[key] || []).push(rec);
	}
	return Object.values(groups).map(parts => {
		parts.sort((a, b) => a.part - b.part);
		let first = parts[0];
		return {
			indexes: parts.map(p => p.index).join(', '),
			state: first.state,
			sender: first.sender,
			time: first.time,
			text: parts.map(p => p.text).join(''),
			total: first.total || parts.length,
			incomplete: first.total > parts.length ? `${parts.length}/${first.total}` : ''
		};
	}).sort((a, b) => +b.indexes.split(',')[0] - +a.indexes.split(',')[0]);
}

function isPureGsm7Single(text) {
	for (let i = 0; i < text.length; i++) {
		let c = text.charCodeAt(i);
		if (c == 0x40 || c == 0x24 || c == 0x0a || c == 0x0d || c == 0x5f || c == 0x20 ||
		    (c >= 0x21 && c <= 0x23) || (c >= 0x25 && c <= 0x3f) ||
		    (c >= 0x41 && c <= 0x5a) || (c >= 0x61 && c <= 0x7a))
			continue;
		return false;
	}
	return true;
}

function smsLengthSummary(text) {
	if (!text)
		return _('0 字（英文最多 1530 字 / 中文最多 670 字，最多 10 段）');
	let len = text.length;
	if (isPureGsm7Single(text)) {
		let segs = len <= 160 ? 1 : Math.ceil(len / 153);
		return _('GSM-7 编码：%d / 1530 字 · 预计 %d 段').format(len, segs);
	}
	let segs = len <= 70 ? 1 : Math.ceil(len / 67);
	return _('UCS-2 编码：%d / 670 字 · 预计 %d 段').format(len, segs);
}

const SMS_CSS = `
.a6-msg{padding:.8rem .9rem;border-radius:.8rem;border:1px solid color-mix(in srgb,currentColor 10%,transparent);
  background:color-mix(in srgb,currentColor 5%,transparent);margin-bottom:.6rem}
.a6-msg-head{display:flex;flex-wrap:wrap;gap:.5rem;align-items:center;font-size:.82rem}
.a6-msg-head b{font-size:.95rem}
.a6-msg-badge{padding:.05rem .45rem;border-radius:999px;background:color-mix(in srgb,#2f7cf6 18%,transparent);color:#2f7cf6;font-size:.72rem}
.a6-msg-time,.a6-msg-idx{opacity:.55;font-size:.75rem}
.a6-msg-idx{margin-left:auto}
.a6-msg-del{padding:.12rem .5rem!important;font-size:.74rem!important;border-radius:.45rem!important}
.a6-msg-body{margin-top:.45rem;font-size:.9rem;line-height:1.5;white-space:pre-wrap;word-break:break-word}
.a6-empty{padding:1.4rem;text-align:center;opacity:.55;font-size:.88rem}
.a6-form-row{display:grid;grid-template-columns:6rem minmax(0,1fr);gap:.55rem 1rem;align-items:center;max-width:40rem}
.a6-form-row label{opacity:.7;font-size:.85rem}
.a6-form-row input,.a6-form-row textarea{padding:.5rem .65rem;border-radius:.55rem;border:1px solid color-mix(in srgb,currentColor 16%,transparent);
  background:color-mix(in srgb,currentColor 5%,transparent);color:inherit;width:100%}
`;

function messageList(self, data) {
	let messages = Array.isArray(data?.messages) ? data.messages : groupMessages(parseMessages(data?.output || ''));
	if (!messages.length)
		return E('div', { 'class': 'a6-empty' }, _('暂无短信（当前模组 MT / SIM 存储为空）'));

	return E('div', {}, messages.map(msg => E('div', { 'class': 'a6-msg' }, [
		E('div', { 'class': 'a6-msg-head' }, [
			E('b', {}, (msg.direction == 'out' ? _('发往 ') : '') + (msg.sender || _('未知号码'))),
			E('span', { 'class': 'a6-msg-badge' }, stateText(msg.state)),
			E('span', { 'class': 'a6-msg-time' }, msg.time || ''),
			(msg.total > 1 && !msg.incomplete) ? E('span', { 'class': 'a6-msg-time' }, _('共 %d 段').format(msg.total)) : '',
			msg.incomplete ? E('span', { 'class': 'a6-msg-time' }, _('分片不完整 %s').format(msg.incomplete)) : '',
			E('span', { 'class': 'a6-msg-idx' }, _('序号 %s').format(msg.indexes)),
			self ? E('button', {
				'class': 'a6-btn a6-msg-del',
				click: ui.createHandlerFn(self, 'handleDeleteIndexes', String(msg.indexes || ''))
			}, _('删除')) : ''
		]),
		E('div', { 'class': 'a6-msg-body' }, msg.text || '')
	])));
}

function smscOf(result) {
	let m = common.resultText(result).match(/\+CSCA:\s*"([^"]+)"/);
	return m ? m[1] : '';
}

return view.extend({
	load() {
		return listSms().then(list => getSmsc().then(smsc => [ list, smsc ]));
	},

	refresh() {
		return listSms().then(list => {
			let box = document.getElementById('a6-sms-list');
			if (box) box.replaceChildren(messageList(this, list));
		});
	},

	showResult(r) {
		let out = document.getElementById('a6-sms-result');
		if (out) out.textContent = common.resultText(r);
	},

	handleRefresh() {
		return this.refresh().then(() => ui.addNotification(null, E('p', {}, _('短信已刷新'))));
	},

	watchSmsJob() {
		if (this._smsJobTimer) clearInterval(this._smsJobTimer);
		let notifiedSent = false;
		let ticks = 0;
		this._smsJobTimer = setInterval(() => {
			ticks++;
			if (ticks > 45) {
				clearInterval(this._smsJobTimer);
				this._smsJobTimer = null;
				return;
			}
			getSmsJob().then(job => {
				if (!job || !job.status || job.status == 'idle') return;
				let out = document.getElementById('a6-sms-result');
				if (out && job.message) out.textContent = job.message;
				if (job.sent && !notifiedSent) {
					notifiedSent = true;
					ui.addNotification(null, E('p', {}, _('短信已在 4G SGs 通道提交成功，正在等待回复并准备自动切回 5G SA')));
					setTimeout(() => this.refresh().catch(() => {}), 3500);
					setTimeout(() => this.refresh().catch(() => {}), 8500);
				}
				if (job.status == 'done' || job.status == 'failed') {
					clearInterval(this._smsJobTimer);
					this._smsJobTimer = null;
					if (job.status == 'done')
						this.refresh().catch(() => {});
					else
						common.callError(_('发送短信'), new Error(job.message || _('4G SGs 自动回落发信失败')));
				}
			}).catch(() => {});
		}, 2000);
	},

	handleSend() {
		let number = document.getElementById('a6-sms-number').value.trim();
		let text = document.getElementById('a6-sms-text').value;
		if (!isPureGsm7Single(text) && text.length > 670) {
			common.callError(_('发送短信'), new Error(_('含中文或扩展符号的短信最多支持 670 个字符（10 段）')));
			return Promise.resolve();
		}
		return sendSms(number, text).then(r => {
			this.showResult(r);
			if (r.code) throw new Error(common.resultText(r));
			if (r.queued) {
				ui.addNotification(null, E('p', {}, _('已启动后台 4G SGs 自动回落发信任务，请查看下方实时状态')));
				this.watchSmsJob();
				return;
			}
			ui.addNotification(null, E('p', {}, _('短信已提交给模组')));
			setTimeout(() => this.refresh().catch(() => {}), 4500);
			setTimeout(() => this.refresh().catch(() => {}), 10500);
		}).catch(e => common.callError(_('发送短信'), e));
	},

	handleDeleteIndexes(indexes) {
		let target = String(indexes || '').trim();
		if (!target) return Promise.resolve();
		return deleteSms(target).then(r => {
			this.showResult(r);
			if (r.code) throw new Error(common.resultText(r));
			return this.refresh();
		}).catch(e => common.callError(_('删除短信'), e));
	},

	handleDelete() {
		let indexes = document.getElementById('a6-sms-index').value.trim();
		return this.handleDeleteIndexes(indexes);
	},

	handleSetSmsc() {
		let number = document.getElementById('a6-smsc').value.trim();
		return setSmsc(number).then(r => this.showResult(r))
			.catch(e => common.callError(_('设置短信中心'), e));
	},

	render(result) {
		let list = result[0] || {}, smsc = result[1] || {};

		return E('div', { 'class': 'a6-page' }, [
			common.style(),
			E('style', {}, SMS_CSS),

			/* 应用内导航：让五个页面看起来是同一个应用（适配 Argon 顶栏半高背景层） */
			E('style', {}, '.a6-page{width:100%}' +
				'.a6-tabs{display:flex;align-items:center;gap:.35rem;flex-wrap:wrap;width:100%;margin:0 0 1rem;padding:.42rem .55rem;border-radius:.85rem;' +
				'background:var(--surface-raised,var(--background-color-high,#fff));border:1px solid var(--border-color,color-mix(in srgb,currentColor 12%,transparent));box-shadow:0 4px 12px rgba(15,23,42,.06)}' +
				'.a6-tab{padding:.42rem .95rem;border-radius:.6rem;font-size:.86rem;font-weight:600;color:var(--text-strong,inherit);opacity:.78;text-decoration:none;transition:background-color .15s,opacity .15s}' +
				'.a6-tab:hover{opacity:1;color:var(--text-strong,inherit);background:var(--surface-inset,color-mix(in srgb,currentColor 8%,transparent));text-decoration:none}' +
				'.a6-tab-on,.a6-tab-on:hover{opacity:1;color:#fff!important;background:#2f7cf6!important}' +
				'.a6-head h2.a6-title{padding:0;background:transparent;box-shadow:none;border-radius:0}'),
			E('style', {}, '.a6-logo{display:none!important}' +
				'.a6-badge-5g{background:#2f7cf6!important;color:#fff!important}' +
				'.a6-badge-lte{background:color-mix(in srgb,currentColor 10%,transparent)!important;color:inherit!important}' +
				'.a6-badge-off{background:color-mix(in srgb,#ef4444 14%,transparent)!important;color:#ef4444!important}' +
				'.a6-pill-on,.a6-tab-on,.a6-btn-primary{background:#2f7cf6!important;border-color:transparent!important;color:#fff!important}' +
				'.a6-title{font-weight:700}' +
				'.a6-card{box-shadow:none}'),
			(() => {
				let items = [ [ 'overview', _('概览') ], [ 'bands', _('频段') ], [ 'network', _('网络') ],
					[ 'sms', _('短信') ], [ 'terminal', _('调试') ] ];
				let base = location.pathname.replace(/\/+$/, '').split('/');
				return E('div', { 'class': 'a6-tabs' }, items.map(function(it) {
					let path = base.slice();
					path[path.length - 1] = it[0];
					return E('a', { 'class': 'a6-tab' + (it[0] == 'sms' ? ' a6-tab-on' : ''), href: path.join('/') }, it[1]);
				}));
			})(),
			E('div', { 'class': 'a6-head' }, [
				E('h2', { 'class': 'a6-title' }, [ _('短信') ]),
				E('button', { 'class': 'a6-btn', click: ui.createHandlerFn(this, 'handleRefresh') }, '↻ ' + _('刷新'))
			]),

			common.card(_('收件箱'), E('div', { id: 'a6-sms-list' }, messageList(this, list))),

			common.card(_('发送短信'), E('div', {}, [
				E('div', { 'class': 'a6-form-row' }, [
					E('label', {}, _('接收号码')),
					E('input', { id: 'a6-sms-number', type: 'tel', placeholder: '10086 / +8613800138000' }),
					E('label', {}, _('内容')),
					E('div', {}, [
						E('textarea', {
							id: 'a6-sms-text', rows: 4, maxlength: 1530,
							placeholder: _('支持超长短信自动分段：英文最多 1530 字，中文最多 670 字'),
							input: function(ev) {
								let el = document.getElementById('a6-sms-count');
								if (el) el.textContent = smsLengthSummary(ev.target.value || '');
							}
						}),
						E('div', { id: 'a6-sms-count', 'style': 'margin-top:.3rem;font-size:.76rem;opacity:.65' }, smsLengthSummary(''))
					])
				]),
				E('div', { 'style': 'margin-top:.8rem' }, [
					E('button', { 'class': 'a6-btn a6-btn-primary', click: ui.createHandlerFn(this, 'handleSend') }, _('发送'))
				]),
				E('p', { 'class': 'a6-note' }, _('通过原生 3GPP MIPC PDU 接口提交，支持超长短信自动拼接发送（GSM-7 ≤1530 字 / UCS-2 ≤670 字，最多 10 段）与 +86 短号自动修正；若 5G SA 未开通 VoNR，将自动回落 4G SGs 发信并留守接收回复后自动切回 5G SA。'))
			])),

			common.card(_('删除与短信中心'), E('div', {}, [
				E('div', { 'class': 'a6-form-row' }, [
					E('label', {}, _('消息序号')),
					E('div', { 'style': 'display:flex;gap:.5rem' }, [
						E('input', { id: 'a6-sms-index', type: 'text', placeholder: '0 或 1, 2, 3', 'style': 'max-width:11rem' }),
						E('button', { 'class': 'a6-btn', click: ui.createHandlerFn(this, 'handleDelete') }, _('删除'))
					])
				]),
				E('div', { 'class': 'a6-form-row', 'style': 'margin-top:.6rem' }, [
					E('label', {}, _('短信中心')),
					E('div', { 'style': 'display:flex;gap:.5rem' }, [
						E('input', { id: 'a6-smsc', value: smscOf(smsc) }),
						E('button', { 'class': 'a6-btn', click: ui.createHandlerFn(this, 'handleSetSmsc') }, _('设置'))
					])
				])
			])),

			common.card(_('操作结果'), E('pre', { id: 'a6-sms-result', 'class': 'a6-raw' }, _('（尚未执行操作）')))
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});

