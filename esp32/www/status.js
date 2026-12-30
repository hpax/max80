var ref_tmr = 0;

async function reset_abc(event) {
    event.preventDefault();
    const form = event.currentTarget;
    const button = form.elements['reset'];
    if (button.disabled)
	return;
    const output = chi(form, 'output');
    button.disabled = true;
    output.textContent = '';
    classmod(form, [['started',1],['done',0],['ok',0],['err',0],['running',1]]);
    try {
	const response = await rpc(RpcOpcode.ABC_RESET);
	if (response.status)
	    throw new Error('RPC error ' + response.status + ' (' + response.detail + ')');
	output.textContent = 'OK';
	classmod(form, [['ok',1],['err',0]]);
    } catch (error) {
	output.textContent = error.message;
	classmod(form, [['ok',0],['err',1]]);
    } finally {
	button.disabled = false;
	classmod(form, [['running',0],['done',1]]);
    }
}

function ref_status(seti) {
    clearTimeout(ref_tmr);
    var rt = document.getElementById('refresh_time');
    const setintv = (seti && rt.checkValidity()) ? '?'+rt.value : '';
    fetchconfig('sys/getstatus' + setintv)
	.then((map) => initform('getstatus',map,true))
	.catch(err => {})
	.finally (() => {
	    const when = parseInt(valval(rt)) * 1000;
	    ref_tmr = setTimeout(ref_status, when);
	});
    fetchconfig('version')
	.then((map) => initform('getstatus',map,true))
	.catch(err => {});
}
