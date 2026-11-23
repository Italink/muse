import {decodeNativeFrame, emptyFrame} from './audio-frame.mjs';
import {connectNative} from './native-source.mjs';

export class AudioSession {
  constructor({onFrame, onState, onError, onMedia}) {
    this.onFrame = onFrame;
    this.onState = onState;
    this.onError = onError;
    this.onMedia = onMedia;
    this.session = null;
    this.streamSequence = 0;
  }

  start() {
    if (this.session) return;
    const session = {streamId: ++this.streamSequence, playing: false};
    this.session = session;
    this.onFrame(emptyFrame(session.streamId));
    this.onState({state: 'loading', kind: 'native'});
    session.connection = connectNative({
      deviceId: '',
      onFrame: value => {
        if (this.session !== session) return;
        if (session.nativeClock !== undefined && session.nativeClock !== value.streamId) {
          session.streamId = ++this.streamSequence;
        }
        session.nativeClock = value.streamId;
        this.onFrame(decodeNativeFrame(value, session.streamId));
        if (!session.playing) {
          session.playing = true;
          this.onState({state: 'playing', kind: 'native'});
        }
      },
      onMedia: value => {
        if (this.session === session) this.onMedia(value);
      },
      onError: error => {
        if (this.session !== session) return;
        this.release();
        this.onState({state: 'error', kind: 'native'});
        this.onError(error.message);
      },
    });
  }

  stop() {
    this.release();
    this.onState({state: 'stopped'});
  }

  release() {
    const session = this.session;
    this.session = null;
    session?.connection?.close();
    this.onFrame(emptyFrame(++this.streamSequence));
  }
}
