"""Validate the local HA blueprint YAML and render its branches without an HA server."""
from pathlib import Path
import yaml
from jinja2 import StrictUndefined
from jinja2.nativetypes import NativeEnvironment


class Loader(yaml.SafeLoader):
    pass


Loader.add_constructor('!input', lambda loader, node: loader.construct_scalar(node))
path = Path(__file__).resolve().parents[1] / 'components/webcfg/smartknob.yaml'
data = yaml.load(path.read_text(encoding='utf8'), Loader=Loader)
env = NativeEnvironment(undefined=StrictUndefined)
slots = ['dev' + str(i) for i in [1,2,3,4,5,6,812345678]]
assert data['trigger_variables']['key'] == 'slot'
assert data['variables']['entity'] == 'appliance'
triggers = data['triggers']
choices = data['actions'][0]['choose']
for slot in slots:
    routes = [(env.from_string(t['topic']).render(key=slot),
               env.from_string(t['payload']).render(key=slot) if t.get('payload')!='1' and 'payload' in t else t.get('payload')) for t in triggers[:5]]
    assert routes == [('smartknob/action', slot+'_on'), ('smartknob/action', slot+'_off'),
                      ('smartknob/level/'+slot+'_temp', None), ('smartknob/level/'+slot+'_fan', None),
                      ('smartknob/level/'+slot+'_sync',None)]


def actions(key, payload, entity='climate.test', fans=None):
    ctx = dict(trigger=dict(id=key, payload=payload), entity=entity,
               state_attr=lambda e, k: dict(fan_modes=fans, min_temp=17, max_temp=30).get(k))
    targets = []
    for item in choices:
        if env.from_string(item['conditions']).render(**ctx):
            event = item['sequence'][0]
            assert event['target']['entity_id'] == 'appliance'
            args = {k: env.from_string(v).render(**ctx) for k, v in event.get('data', {}).items()}
            targets.append((event['action'], args))
    return targets


for power in ['on', 'off']:
    assert actions('power_'+power, 'dev1_'+power, 'light.test') == [('homeassistant.turn_'+power, {})]
for bad in ['16', '31', '', 'nan', '26.9']:
    assert not actions('temperature', bad)
assert not actions('temperature', '26', 'light.test')
for t in range(17, 31):
    assert actions('temperature', str(t)) == [('climate.set_temperature', {'temperature': t})]
fans = ['auto', 'low', 'medium', 'high']
for i, fan in enumerate(fans):
    assert actions('fan', str(i), fans=fans) == [('climate.set_fan_mode', {'fan_mode': fan})]
assert not actions('fan', '4', fans=fans)
assert not actions('fan', '0')
print('HA YAML and templates: six slots, power, temperature limits and fan modes passed')

for name in ['automation', 'blueprint']:
    file = path.parents[2]/'build/audit/web'/(name+'.yaml')
    if file.exists():
        rule = yaml.load(file.read_text(encoding='utf8'),Loader=Loader)
        assert rule['variables']['device_key']=='dev4'
        assert rule['trigger_variables']['key']=='dev4'
        assert rule['actions'][1]['action']=='mqtt.publish'
        assert rule['triggers'][5]['entity_id']==rule['variables']['entity']
        assert rule['actions'][1]['data']['retain'] is False
        if name=='blueprint':
            assert list(rule['blueprint']['input'])==['appliance']
        else:
            assert rule['variables']['entity']=='climate.bedroom'
publish = data['actions'][1]['data']
assert env.from_string(publish['topic']).render(device_key='dev4')=='smartknob/state/dev4'
template=env.from_string(publish['payload'])
for entity,state,t,f,trigger,value,expected in [
        ('climate.ac','cool',25,'high','read','123456','1|25|3|123456'),
        ('climate.ac','off',19.5,'auto','changed','','0|-1|0|0'),
        ('light.bed','on',25,'auto','changed','','1|-1|-1|0'),
        ('climate.ac','unavailable',26,'medium','heartbeat','','-1|-1|-1|0'),
        ('climate.ac','heat',None,None,'startup','','1|-1|-1|0')]:
    result=template.render(entity=entity,states=lambda e:state,
        state_attr=lambda e,k:{'temperature':t,'fan_mode':f}[k],trigger=dict(id=trigger,payload=value))
    assert result==expected,(result,expected)
print('HA report templates, sync response and availability passed')
