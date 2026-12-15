const validId = (id) => typeof id === 'string' && id.length > 0 &&
  id.length <= 512 && id.trim() === id;

/** Local intent only. No operation here opens a channel or starts capture/playback. */
export function createVoiceControls() {
  let state = 'LEFT';
  let selfMuted = true;
  let deafened = false;
  let sendConsent = false;
  let receiveConsent = false;
  let deviceGranted = false;
  let pushToTalk = false;
  const muted = new Set();

  function resetConnection(nextState) {
    state = nextState;
    pushToTalk = false;
    deviceGranted = false;
    sendConsent = false;
    receiveConsent = false;
  }
  function boolean(value) {
    if (typeof value !== 'boolean') throw new TypeError('boolean required');
    return value;
  }
  return Object.freeze({
    // User must explicitly opt in to a channel on every authorization attempt.
    join(decision, channelConsent) {
      resetConnection(channelConsent === true && decision?.ok === true &&
        decision.transport === 'UNAVAILABLE' ? 'AUTHORIZED_TRANSPORT_UNAVAILABLE' : 'PERMISSION_DENIED');
      return state;
    },
    reconcile(decision) {
      if (state !== 'AUTHORIZED_TRANSPORT_UNAVAILABLE') return state;
      if (decision?.ok !== true || decision.transport !== 'UNAVAILABLE') {
        resetConnection('PERMISSION_DENIED');
      }
      return state;
    },
    leave() { resetConnection('LEFT'); },
    disconnect() { resetConnection('TRANSPORT_FAILED'); },
    setSelfMuted(value) {
      selfMuted = boolean(value);
      if (selfMuted) pushToTalk = false;
    },
    setDeafened(value) { deafened = boolean(value); },
    setDeviceGranted(value) {
      deviceGranted = boolean(value);
      if (!deviceGranted) pushToTalk = false;
    },
    setSendConsent(value) {
      sendConsent = boolean(value);
      if (!sendConsent) pushToTalk = false;
    },
    setReceiveConsent(value) { receiveConsent = boolean(value); },
    setPushToTalk(value) {
      const requested = boolean(value);
      pushToTalk = requested && state === 'AUTHORIZED_TRANSPORT_UNAVAILABLE' &&
        !selfMuted && deviceGranted && sendConsent;
    },
    setParticipantMuted(accountId, value) {
      if (!validId(accountId)) throw new TypeError('account ID required');
      if (boolean(value)) muted.add(accountId);
      else muted.delete(accountId);
    },
    snapshot() {
      return Object.freeze({
        state, selfMuted, deafened, deviceGranted, sendConsent, receiveConsent,
        pushToTalk, mutedParticipants: Object.freeze([...muted]),
        // No provider or media channel is installed, regardless of local intent.
        sending: false, receiving: false
      });
    }
  });
}
