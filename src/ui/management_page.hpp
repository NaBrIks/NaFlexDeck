// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

namespace naflexdeck
{
	inline constexpr char management_page[] = R"HTML(<!doctype html>
<html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Настройки NaFlexDeck</title>
<style>
:root{color-scheme:light dark;font:16px system-ui}body{margin:28px auto;max-width:560px;padding:0 16px}
h1{font-size:1.45rem}fieldset{margin:16px 0;padding:12px 16px}label{display:flex;gap:8px;align-items:center;justify-content:space-between;min-height:32px}
input[type=password]{width: min(55%,230px)}input[type=number]{width:70px}button{min-height:32px}output{display:block;min-height:24px}
.upload{display:flex;gap:8px;align-items:center;flex-wrap:wrap}.upload input{max-width:100%}
</style>
<h1>Настройки NaFlexDeck</h1>
<label>Токен пульта <input id="token" type="password" autocomplete="off"></label>
<button id="read" type="button">Прочитать настройки</button>
<fieldset id="audio" disabled><legend>Отображение звука</legend>
<label>Фейдеры <input type="checkbox" name="faders"></label>
<label>Индикаторы <input type="checkbox" name="meters"></label>
<label>Кнопки отключения звука <input type="checkbox" name="mute"></label>
<label>Усиление в дБ <input type="checkbox" name="gain"></label>
<label>Числа на шкале <input type="checkbox" name="numbers"></label>
<label>Размер цифр <input type="number" name="bitmap_scale" min="1" max="3"></label>
<label>Минимум фейдера, дБ <input type="number" name="minimum_db" min="-96" max="0"></label>
<label>Максимум фейдера, дБ <input type="number" name="maximum_db" min="0" max="6"></label>
</fieldset>
<fieldset><legend>Экраны, меню и палитры</legend><div class="upload">
<input id="file" type="file" accept=".cbor" aria-label="Пакет проекта CBOR"><button id="apply" type="button">Применить пакет</button>
</div></fieldset>
<output id="result" role="status"></output>
<p style="font-size:.85rem;opacity:.75">NaBrIks · NaFlexDeck — Бесплатная некоммерческая прошивка (Не для продажи)</p>
<script>
const id=name=>document.getElementById(name), token=id('token'), result=id('result'), audio=id('audio');
const request=(path, options={})=>fetch('/api/panel/'+path,{...options,headers:{...options.headers,Authorization:'Bearer '+token.value}});
async function check(res){if(!res.ok)throw Error(await res.text());return res;}
async function load(){const data=await (await check(await request('audio'))).json();
 for(const field of audio.querySelectorAll('input')){
  if(field.type==='checkbox')field.checked=data[field.name];else field.value=data[field.name];
 }
}
async function change(path, options){
 const accepted=await check(await request(path,{method:'POST',...options}));
 const ticket=await accepted.text();
 for(let i=0;i<100;i++){
  const reply=await request('status?ticket='+encodeURIComponent(ticket));
  if(reply.status!==202){await check(reply);return;}
  await new Promise(resolve=>setTimeout(resolve,150));
 }
 throw Error('Пульт ещё применяет изменение');
}
async function run(task){id('read').disabled=id('apply').disabled=audio.disabled=true;result.textContent='';
 try{await task();result.textContent='Готово';}catch(error){result.textContent=error.message;}
 finally{id('read').disabled=id('apply').disabled=false;}
}
id('read').onclick=()=>run(async()=>{await load();audio.disabled=false;});
audio.onchange=event=>{
 const field=event.target;
 if(!field.reportValidity())return;
 const value=field.type==='checkbox'?Number(field.checked):field.value;
 run(async()=>{try{await change('audio?'+new URLSearchParams({key:field.name,value}));}
 finally{await load();audio.disabled=false;}});
};
id('apply').onclick=()=>run(async()=>{const file=id('file').files[0];if(!file)throw Error('Выберите пакет CBOR');
 await change('project',{body:file,headers:{'Content-Type':'application/cbor'}});
 await load();audio.disabled=false;
});
</script></html>)HTML";
}
