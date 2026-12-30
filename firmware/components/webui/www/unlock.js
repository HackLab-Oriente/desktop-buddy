// What the buddy asks for before it lets a browser change something: the PIN on
// its screen, or the password the owner chose. Which one comes in its 401.

const WRONG = {
  pin: 'Ese no es el PIN. Míralo otra vez en la pantalla del buddy.',
  password: 'Esa no es la contraseña.',
};
const WAIT = {
  locked: 'Demasiados intentos. Espera un minuto y vuelve a probar.',
  wait: 'Ese PIN se venció. Puedes pedir otro en medio minuto.',
};
const NO_ANSWER = 'El buddy no responde. Revisa que esté encendido y en tu misma red.';

const dialog = document.createElement('dialog');
dialog.className = 'unlock';
dialog.setAttribute('aria-labelledby', 'unlock-title');
dialog.innerHTML = `
  <form novalidate>
    <h2 id="unlock-title"></h2>
    <p id="unlock-help"></p>
    <input id="unlock-secret" aria-labelledby="unlock-title" aria-describedby="unlock-help">
    <p class="message error" role="alert"></p>
    <div class="buttons">
      <button type="submit">Continuar</button>
      <button type="button" class="again">Mostrar PIN</button>
      <button type="button" class="cancel">Cancelar</button>
    </div>
  </form>`;
document.body.append(dialog);
const $ = (selector) => dialog.querySelector(selector);
const input = $('input');
const message = $('.message');

// What the page under it does with Escape or the arrows is not for now.
dialog.addEventListener('keydown', (ev) => ev.stopPropagation());

let asking = null;

// True once this browser is in; false if the owner gave up. `post` sends a body
// to the buddy, and throws when there is no answer.
// Two changes at once, a form and the terminal, wait for the same answer.
export function unlock(mode, post) {
  asking ||= ask(mode, post).finally(() => { asking = null; });
  return asking;
}

function ask(mode, post) {
  const pin = mode === 'pin';
  $('h2').textContent = pin ? 'Escribe el PIN del buddy' : 'Escribe la contraseña del buddy';
  $('#unlock-help').textContent = pin
    ? 'Son los seis números que tiene ahora en la pantalla. Duran dos minutos.'
    : 'Si la olvidaste, mantén BOOT 10 s en la placa: borra todos los ajustes, también la red, y lo que sabe de ti.';
  $('.again').hidden = !pin;
  input.type = pin ? 'text' : 'password';
  input.inputMode = pin ? 'numeric' : 'text';
  input.autocomplete = pin ? 'off' : 'current-password';
  input.maxLength = pin ? 7 : 64;   // room for a space in the middle, as it is shown
  message.textContent = '';

  return new Promise((done) => {
    let open = true;
    let busy = false;
    const say = (text) => {
      message.textContent = text;
      input.value = '';
      input.focus();
    };
    // One question at a time, and an answer that comes late is for nobody.
    const send = async (path, body, then) => {
      if (busy) return;
      busy = true;
      message.textContent = '';
      let res = null;
      try {
        res = await post(path, body);
      } catch (err) {
        console.error(err);
      }
      busy = false;
      if (!open) return;
      if (res === null) say(NO_ANSWER);
      else if (res.status === 429) say(WAIT[res.text]);
      else then(res);
    };
    const showPin = () => send('/pin', '', (res) => {
      if (!res.ok) say('El buddy no pudo mostrar un PIN (error ' + res.status + ').');
      else input.focus();
    });
    const close = (result) => {
      open = false;
      input.value = '';
      if (dialog.close) dialog.close();
      else dialog.removeAttribute('open');
      done(result);
    };

    $('form').onsubmit = (ev) => {
      ev.preventDefault();
      const typed = pin ? input.value.replace(/\s/g, '') : input.value;
      if (!typed) return input.focus();
      send('/login', typed, (res) => {
        if (res.ok) close(true);
        else if (res.text === 'no pin') say('Ese PIN ya no sirve. Pide otro con «Mostrar PIN».');
        else say(res.text === 'wrong' ? WRONG[mode] : 'El buddy no pudo comprobarlo (error ' + res.status + ').');
      });
    };
    $('.again').onclick = showPin;
    $('.cancel').onclick = () => close(false);
    dialog.oncancel = (ev) => {   // Escape
      ev.preventDefault();
      close(false);
    };
    // iOS 15 before 15.4 has no dialogs. The style is enough to see it there.
    if (dialog.showModal) dialog.showModal();
    else dialog.setAttribute('open', '');
    input.value = '';
    input.focus();
    if (pin) showPin();
  });
}
