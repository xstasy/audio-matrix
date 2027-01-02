#!/usr/bin/env bash
# Only synthetic tones, in a private PipeWire/WirePlumber graph.
set -euo pipefail
for program in pipewire pipewire-pulse wireplumber pacat parec pactl pw-cli pw-dump pw-link python3; do
    command -v "$program" >/dev/null || exit 77
done
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
service=$(realpath "$1")
work=$(mktemp -d)
export HOME=$work XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_STATE_HOME=$work/state
export XDG_RUNTIME_DIR=$work PIPEWIRE_RUNTIME_DIR=$work PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER=unix:$work/pulse/native DBUS_SESSION_BUS_ADDRESS=unix:path=$work/no-session
unset DISPLAY WAYLAND_DISPLAY PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME WIREPLUMBER_CONFIG_DIR
cd "$work"
cleanup() {
    local status=$?
    if ((status)); then
        cat ./*.log >&2 || :
        pw-link -iol >&2 || :
    fi
    jobs -pr | xargs -r kill 2>/dev/null || :
    wait || :
    rm -rf -- "$work"
}
trap cleanup EXIT
mkdir -p config/wireplumber/wireplumber.conf.d config/pipewire/pipewire.conf.d config/LocalAudio/Fluxer
mkdir -p data/wireplumber/scripts
cp "$root/routing/90-discord-a2.conf" config/wireplumber/wireplumber.conf.d/
cp "$root/routing/discord-a2.lua" data/wireplumber/scripts/
cat >config/wireplumber/wireplumber.conf.d/99-test.conf <<'CONF'
wireplumber.profiles = {
  main = { hardware.audio = disabled hardware.bluetooth = disabled hardware.video-capture = disabled }
}
CONF
cat >config/pipewire/pipewire.conf.d/99-test.conf <<'CONF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = bus_game
      media.class = Audio/Sink audio.position = [ FL FR ] priority.session = 500 } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = bus_chat
      media.class = Audio/Sink audio.position = [ FL FR FC LFE RL RR SL SR ] priority.session = 300 } }
]
CONF
pipewire >pipewire.log 2>&1 &
for i in {1..100}; do [[ -S pipewire-0 ]] && break; sleep .04; done
wireplumber >wireplumber.log 2>&1 &
pipewire-pulse >pulse.log 2>&1 &
"$service" >service.log 2>&1 &
for i in {1..100}; do
    if [[ -S audio-matrix-participants-v1.sock ]] && pactl list short sinks 2>/dev/null | grep -q bus_chat; then break; fi
    sleep .04
done
python3 - <<'PY'
import array, json, math, os, pathlib, signal, socket, subprocess, time, threading
def save(user, mute=False, volume=0, plugins=None, denoise="off", cues=None):
    settings=dict(volume=volume,muted=mute,denoise=denoise,gate=False,gateDb=-45,compressor=False,threshold=-18,ratio=3,
        limiter=False,ceiling=-1,normalize=False,target=-18,eq=False,preamp=0,bands=[dict(hz=100,gain=0,q=1,type=0)],plugins=plugins or [])
    if cues is not None: settings["vocalCues"]=cues
    profile=pathlib.Path("config/LocalAudio/Fluxer/"+user+".json")
    tmp=profile.with_suffix(".tmp")
    tmp.write_text(json.dumps(settings))
    tmp.replace(profile)
def connect():
    client=socket.socket(socket.AF_UNIX); client.settimeout(6)
    client.connect('audio-matrix-participants-v1.sock')
    client.sendall(b'{"op":"hello","v":1}\n')
    f=client.makefile('rb')
    assert json.loads(f.readline())==dict(op='hello',v=1)
    return client,f
client,f=connect()
def request(user,name):
    client.sendall((json.dumps(dict(op='open',id=user,username=name))+'\n').encode())
    while True:
        route=json.loads(f.readline())
        if route['id']==user and route['target']:return route['target']
save('123',True)
a=request('123','Alice')
b=request('456','Bob')
assert a!=b
def tone(user,name,dest,level,channel):
    helper=os.getenv('FLUXER_PARTICIPANT_BIN')
    args=[helper,user,name,'48000',dest] if helper else ['pacat','--playback','--rate=48000','--channels=2','--format=float32le','--latency-msec=25','-d',dest]
    p=subprocess.Popen(args,stdin=subprocess.PIPE,bufsize=0)
    def write():
        block=array.array('f',(level*math.sin(2*math.pi*(i//2)/48) if i%2==channel else 0 for i in range(960))).tobytes()
        try:
            t=time.monotonic()
            while True:
                p.stdin.write(block);p.stdin.flush();t+=.01
                time.sleep(max(0,t-time.monotonic()))
        except (BrokenPipeError, ValueError):pass
    threading.Thread(target=write,daemon=True).start()
    return p
alice=tone('123','Alice',a,.12,0)
bob=tone('456','Bob',b,.08,1)
def check(left,right):
    time.sleep(.35)
    with subprocess.Popen(['parec','--format=float32le','--rate=48000','--channels=8','--channel-map=front-left,front-right,front-center,lfe,rear-left,rear-right,side-left,side-right','--latency-msec=30','-d','bus_chat.monitor'],stdout=subprocess.PIPE) as p:
        samples=array.array('f',p.stdout.read(48000*8*4//4));p.terminate()
    levels=[max(map(abs,samples[i::8])) for i in range(2)]
    print('Chat peak',levels,flush=True)
    assert all(abs(a-b)<.003 for a,b in zip(levels,[left,right])),(levels,left,right)
check(0,.08)
if os.getenv('FLUXER_PARTICIPANT_BIN'):
    nodes=[n['info']['props'] for n in json.loads(subprocess.check_output(['pw-dump'])) if n['type'].endswith(':Node')]
    for key,name in [('123','Alice'),('456','Bob')]:
        found=[p for p in nodes if p.get('node.name')=='fluxer-user-'+key]
        assert len(found)==1 and found[0]['media.name']=='fluxer-user-'+name+'-'+key,found
    # Simulate an older defaults service restoring a dry stereo Chat
    # cable. Alice is muted, so even one surviving bypass is audible.
    def dry_links():
        objects=json.loads(subprocess.check_output(['pw-dump']))
        names={obj['id']:obj['info']['props'].get('node.name') for obj in objects if obj['type'].endswith(':Node')}
        return [obj for obj in objects if obj['type'].endswith(':Link')
                and names.get(obj['info']['output-node-id'])=='fluxer-user-123'
                and names.get(obj['info']['input-node-id'])=='bus_chat']
    def bypass():
        for ch in ('FL','FR'):
            subprocess.run(['pw-link','fluxer-user-123:output_'+ch,'bus_chat:playback_'+ch],check=True)
    bypass()
    check(0,.08)
    assert not dry_links(), 'managed caller still has an unprocessed route'
save('123',False,-6.0206)
check(.06,.08)
save('123',False,-6.0206,cues=dict(enabled=True,selected=0,model=1,background=0,buffered=True))
check(.06,.08)
assert json.load(open('audio-matrix-participants/123.json'))['cueModel']==1
assert json.load(open('audio-matrix-participants/456.json'))['cueModel']==-1
save('456',True)
check(.06,0)
# A graph restart replaces Chat while the broker, workers and writers stay up.
# Both private routes must wait for Chat, even with a higher priority Game sink.
def wait_routes(expected):
    while expected:
        route=json.loads(f.readline())
        if route['target']==expected.get(route['id']):
            del expected[route['id']]
def graph_nodes():
    objects=json.loads(subprocess.check_output(['pw-dump']))
    names={o['id']:o['info']['props'].get('node.name') for o in objects if o['type'].endswith(':Node')}
    for obj in objects:
        if obj['type'].endswith(':Link') and names.get(obj['info']['output-node-id']) in (a+'_out',b+'_out'):
            assert names.get(obj['info']['input-node-id'])=='bus_chat', 'participant routed outside Chat'
    return names
for muted in (True,False):
    if not muted:
        save('456',False)
        check(.06,.08)
    chat,=[key for key,name in graph_nodes().items() if name=='bus_chat']
    subprocess.run(['pw-cli','destroy',str(chat)],check=True)
    wait_routes({'123':'','456':''})
    names=graph_nodes().values()
    assert 'bus_chat' not in names and {a,b,a+'_out',b+'_out'} <= set(names), 'lost private routes while waiting'
    subprocess.run(['pw-cli','create-node','adapter','{ factory.name = support.null-audio-sink node.name = bus_chat '
        'media.class = Audio/Sink audio.position = [ FL FR FC LFE RL RR SL SR ] priority.session = 300 object.linger = true }'],check=True)
    wait_routes({'123':a,'456':b})
    check(.06,0 if muted else .08)
    assert json.load(open('audio-matrix-participants/123.json'))['cueModel']==1
save('456',True)
save('123',False,-6.0206,[dict(id="lv2:urn:no-such-effect",uid="a"*32,params={},enabled=True)])
check(.06,0)
assert json.load(open('audio-matrix-participants/123.json'))['warning']
pathlib.Path("config/LocalAudio/Fluxer/123.json").write_text("{")
check(0,0)
save('123',False,-6.0206)
check(.06,0)
# Kill only Alice's test child. The broker must take the route down and
# re-advertise a fresh, safe endpoint without changing the saved gain.
owner=json.load(open('audio-matrix-participants/123.json'))['pid']
children=pathlib.Path(f'/proc/{owner}/task/{owner}/children').read_text().split()
worker,=[pid for pid in children if b'--worker\x00123\x00' in pathlib.Path(f'/proc/{pid}/cmdline').read_bytes()]
alice.terminate()
os.kill(int(worker),signal.SIGKILL)
gone=False
while True:
    route=json.loads(f.readline())
    if route['id']!='123': continue
    if not route['target']: gone=True
    elif gone and route['target']!=a:
        a=route['target']
        break
alice=tone('123','Alice',a,.12,0)
check(.06,0)
if os.getenv('FLUXER_PARTICIPANT_BIN'):
    bypass()
    check(.06,0)
    assert not dry_links(), 'dry copy after processor restart'
def warning():
    return json.load(open('audio-matrix-participants/123.json'))['warning']
assert 'External effects bypassed' in warning() and 'DeepFilterNet' not in warning()
# Recovery must not load DeepFilterNet even on a subsequent settings change.
# Keep the requested mode on disk for a clean retry on the next call.
save('123',True,denoise="deep")
check(0,0)
assert 'DeepFilterNet bypassed. Using RNNoise.' in warning()
assert json.load(open('config/LocalAudio/Fluxer/123.json'))['denoise']=='deep'
save('123',True)
check(0,0)
alice.terminate(); bob.terminate()
client.close();f.close()
time.sleep(.6)
assert not list(pathlib.Path('audio-matrix-participants').glob('*.json'))
client,f=connect()
a=request('123','New Name')
alice=tone('123','New Name',a,.12,0)
check(0,0)
assert json.load(open('audio-matrix-participants/123.json'))['username']=='New Name'
alice.terminate()
client.close(); f.close()
# With no active callers, ordinary clients still reach the same Chat bus.
time.sleep(.45)
assert not list(pathlib.Path('audio-matrix-participants').glob('*.json'))
if os.getenv('FLUXER_PARTICIPANT_BIN'):
    player=tone('123','Independent','bus_chat',.12,0)
    check(.12,0)
    player.terminate()
PY
