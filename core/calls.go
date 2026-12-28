package main

import (
	"context"
	"encoding/base64"
	"encoding/binary"
	"math"
	"sync"
	"time"

	"github.com/purpshell/meowcaller"
)

// callState tracks the single active 1:1 call.
type callState struct {
	call      *meowcaller.Call
	jid       string
	name      string
	video     bool
	muted     bool
	peerMuted bool
	incoming  bool
	src       *queueSource
}

// queueSource is a meowcaller.AudioSource fed by audio_in commands
// (s16le 16 kHz mono). It yields 60 ms frames (960 samples); when the GUI
// sends nothing it yields silence so the call stays alive.
type queueSource struct {
	frames chan []float32
	done   chan struct{}
	once   sync.Once
}

func newQueueSource() *queueSource {
	return &queueSource{frames: make(chan []float32, 50), done: make(chan struct{})}
}

func (q *queueSource) pushPCM(pcm []byte) {
	// Split into FrameSamples-sized frames, zero-padding the tail.
	frameBytes := meowcaller.FrameSamples * 2
	for len(pcm) > 0 {
		n := frameBytes
		if len(pcm) < n {
			n = len(pcm)
		}
		frame := make([]float32, meowcaller.FrameSamples)
		for i := 0; i < n/2; i++ {
			frame[i] = float32(int16(binary.LittleEndian.Uint16(pcm[2*i:]))) / 32768.0
		}
		select {
		case q.frames <- frame:
		default: // GUI is ahead of realtime; drop rather than stall stdin
		}
		pcm = pcm[n:]
	}
}

func (q *queueSource) ReadFrame() ([]float32, error) {
	select {
	case f := <-q.frames:
		return f, nil
	case <-q.done:
		return nil, errCallEnded
	case <-time.After(80 * time.Millisecond):
		return make([]float32, meowcaller.FrameSamples), nil // silence
	}
}

func (q *queueSource) Close() error {
	q.once.Do(func() { close(q.done) })
	return nil
}

type callEndedError struct{}

func (callEndedError) Error() string { return "call ended" }

var errCallEnded = callEndedError{}

// attachCall wires media sinks/source and lifecycle callbacks, then emits
// the initial call event.
func (b *realBackend) attachCall(cs *callState, initialState string) {
	cs.src = newQueueSource()
	cs.call.Play(cs.src)
	cs.call.Receive(meowcaller.SinkFunc(func(frame []float32) {
		pcm := make([]byte, len(frame)*2)
		for i, s := range frame {
			v := int32(math.Round(float64(s) * 32767))
			if v > 32767 {
				v = 32767
			} else if v < -32768 {
				v = -32768
			}
			binary.LittleEndian.PutUint16(pcm[2*i:], uint16(int16(v)))
		}
		b.em.audioOut(base64.StdEncoding.EncodeToString(pcm))
	}))
	cs.call.ReceiveVideo(meowcaller.VideoSinkFunc(func(accessUnit []byte) {
		b.em.videoOut(base64.StdEncoding.EncodeToString(accessUnit))
	}))
	cs.call.OnStateChange(func(phase meowcaller.CallPhase) {
		b.onCallPhase(cs, phase)
	})
	cs.call.OnEnd(func(reason string) {
		b.finishCall(cs, reason)
	})
	cs.call.OnMuteState(func(peerMuted bool) {
		b.mu.Lock()
		cs.peerMuted = peerMuted
		b.mu.Unlock()
		b.emitCall(cs, "active", "")
	})
	cs.call.OnVideoState(func(vs meowcaller.VideoState) {
		if vs.Active || vs.Upgrade {
			b.mu.Lock()
			cs.video = true
			b.mu.Unlock()
		}
		b.emitCall(cs, "active", "")
	})
	b.emitCall(cs, initialState, "")
}

func (b *realBackend) emitCall(cs *callState, state, text string) {
	b.mu.Lock()
	jid, name, video, muted, peerMuted := cs.jid, cs.name, cs.video, cs.muted, cs.peerMuted
	b.mu.Unlock()
	b.em.call(state, jid, name, video, muted, peerMuted, text)
}

func (b *realBackend) onCallPhase(cs *callState, phase meowcaller.CallPhase) {
	switch phase {
	case meowcaller.CallPhaseCalling, meowcaller.CallPhaseRinging:
		if cs.incoming {
			b.emitCall(cs, "incoming", "")
		} else {
			b.emitCall(cs, "calling", "")
		}
	case meowcaller.CallPhaseConnecting:
		b.emitCall(cs, "connecting", "")
	case meowcaller.CallPhaseActive:
		b.emitCall(cs, "active", "")
	case meowcaller.CallPhaseEnded:
		b.finishCall(cs, "")
	}
}

func (b *realBackend) finishCall(cs *callState, reason string) {
	b.mu.Lock()
	if b.call != cs {
		b.mu.Unlock()
		return
	}
	b.call = nil
	b.mu.Unlock()
	if cs.src != nil {
		_ = cs.src.Close()
	}
	b.emitCall(cs, "ended", reason)
}

func (b *realBackend) onIncomingCall(call *meowcaller.Call) {
	peer := call.Peer().ToNonAD()
	cs := &callState{
		call: call, jid: peer.String(), incoming: true,
		name: b.displayName(peer, ""), video: call.IsVideo(),
	}
	b.mu.Lock()
	if b.call != nil {
		b.mu.Unlock()
		_ = call.Reject() // already in a call
		return
	}
	b.call = cs
	b.mu.Unlock()
	b.attachCall(cs, "incoming")
}

func (b *realBackend) callStart(cmd Command) {
	jid, err := parseRecipient(cmd.JID)
	if err != nil {
		b.em.errorf("%v", err)
		return
	}
	if isBotJID(jid) {
		b.em.call("error", jid.String(), "Muse", cmd.Video, false, false, "Muse kan niet gebeld worden")
		return
	}
	if isGroupJID(jid) {
		b.em.call("error", jid.String(), b.displayName(jid, ""), cmd.Video, false, false, "Groepsgesprekken worden nog niet ondersteund")
		return
	}
	b.mu.Lock()
	caller := b.caller
	busy := b.call != nil
	b.mu.Unlock()
	if caller == nil {
		b.em.call("error", jid.String(), "", cmd.Video, false, false, "Niet verbonden")
		return
	}
	if busy {
		b.em.call("error", jid.String(), "", cmd.Video, false, false, "Er is al een gesprek bezig")
		return
	}
	name := b.displayName(jid, "")
	b.em.call("calling", jid.String(), name, cmd.Video, false, false, "")
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	call, err := caller.CallWithOptions(ctx, jid.String(), meowcaller.CallOptions{Video: cmd.Video})
	if err != nil {
		b.em.call("error", jid.String(), name, cmd.Video, false, false, "Call failed: "+err.Error())
		return
	}
	cs := &callState{call: call, jid: jid.String(), name: name, video: cmd.Video}
	b.mu.Lock()
	b.call = cs
	b.mu.Unlock()
	b.attachCall(cs, "calling")
}

func (b *realBackend) currentCall() *callState {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.call
}

func (b *realBackend) callAnswer() {
	cs := b.currentCall()
	if cs == nil {
		return
	}
	b.emitCall(cs, "connecting", "")
	if err := cs.call.Answer(); err != nil {
		b.em.call("error", cs.jid, cs.name, cs.video, cs.muted, cs.peerMuted, "Answer failed: "+err.Error())
	}
}

func (b *realBackend) callReject() {
	cs := b.currentCall()
	if cs == nil {
		return
	}
	_ = cs.call.Reject()
	b.finishCall(cs, "")
}

func (b *realBackend) callHangup() {
	cs := b.currentCall()
	if cs == nil {
		return
	}
	_ = cs.call.Hangup()
	b.finishCall(cs, "")
}

func (b *realBackend) callMute(muted bool) {
	cs := b.currentCall()
	if cs == nil {
		return
	}
	if err := cs.call.SetMuted(muted); err != nil {
		b.em.errorf("mute: %v", err)
		return
	}
	b.mu.Lock()
	cs.muted = muted
	b.mu.Unlock()
	b.emitCall(cs, "active", "")
}

func (b *realBackend) callVideo(on bool) {
	cs := b.currentCall()
	if cs == nil {
		return
	}
	var err error
	if on {
		err = cs.call.StartVideo()
		if err != nil {
			err = cs.call.AcceptVideo()
		}
	} else {
		err = cs.call.StopVideo()
	}
	if err != nil {
		// Fall back to the generic toggle.
		err = cs.call.SetVideoEnabled(on)
	}
	if err != nil {
		b.em.errorf("video schakelen: %v", err)
		return
	}
	b.mu.Lock()
	cs.video = on
	b.mu.Unlock()
	b.emitCall(cs, "active", "")
}

func (b *realBackend) audioIn(b64 string) {
	cs := b.currentCall()
	if cs == nil || cs.src == nil {
		return
	}
	pcm, err := base64.StdEncoding.DecodeString(b64)
	if err != nil {
		return
	}
	cs.src.pushPCM(pcm)
}

func (b *realBackend) videoIn(b64 string) {
	cs := b.currentCall()
	if cs == nil {
		return
	}
	au, err := base64.StdEncoding.DecodeString(b64)
	if err != nil || len(au) == 0 {
		return
	}
	if err := cs.call.SendVideo(au); err != nil {
		logf("SendVideo: %v", err)
	}
}
