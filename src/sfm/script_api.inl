// Made from script_api.py by tests/embed.py. Do not edit.
static const char *const s_ScriptApi[] =
{
R"SFMPY(# The modules SFM scripts use: sfm, sfmUtils, vs, sfmApp.
# Written for this project against the way the scripts people share use them; no Valve code.
# script_api.inl is made from this file by tests/embed.py.
import _host, sys, math, builtins
_c = _host.call

AT_ELEMENT, AT_INT, AT_FLOAT, AT_BOOL, AT_STRING, AT_VOID, AT_TIME, AT_COLOR, AT_VECTOR2, AT_VECTOR3, AT_VECTOR4, AT_QANGLE, AT_QUATERNION, AT_VMATRIX = range(1, 15)
_ARRAY = 14


# ---------------------------------------------------------------- values
class _Vec(object):
    _names = 'xyzw'
    def __init__(self, *a):
        n = self._n
        if len(a) == 1 and not isinstance(a[0], (int, float)):
            a = tuple(a[0])
        v = [float(i) for i in a] + [0.0] * n
        object.__setattr__(self, '_v', v[:n])
    def __getattr__(self, k):
        i = self._names.find(k)
        if len(k) != 1 or i < 0 or i >= self._n:
            raise AttributeError(k)
        return self._v[i]
    def __setattr__(self, k, x):
        i = self._names.find(k)
        if len(k) != 1 or i < 0 or i >= self._n:
            raise AttributeError(k)
        self._v[i] = float(x)
    def __getitem__(self, i): return self._v[i]
    def __setitem__(self, i, x): self._v[i] = float(x)
    def __len__(self): return self._n
    def __iter__(self): return iter(self._v)
    def __eq__(self, o): return type(o) is type(self) and o._v == self._v
    def __add__(self, o): return type(self)([a + b for a, b in zip(self._v, o)])
    def __sub__(self, o): return type(self)([a - b for a, b in zip(self._v, o)])
    def __neg__(self): return type(self)([-a for a in self._v])
    def __mul__(self, o):
        if isinstance(o, (int, float)):
            return type(self)([a * o for a in self._v])
        return type(self)([a * b for a, b in zip(self._v, o)])
    def __rmul__(self, o): return self * o
    def __truediv__(self, o): return type(self)([a / o for a in self._v])
    def __repr__(self): return '(' + ', '.join(['%g' % a for a in self._v]) + ')'
    def __str__(self): return self.__repr__()
    def Init(self, *a): self._v[:] = type(self)(*a)._v
    def Dot(self, o): return sum([a * b for a, b in zip(self._v, o)])
    def Length(self): return math.sqrt(self.Dot(self))
    def LengthSqr(self): return self.Dot(self)
    def DistTo(self, o): return (self - o).Length()
    def NormalizeInPlace(self):
        l = self.Length()
        if l > 0:
            self._v[:] = [a / l for a in self._v]
        return l
    def Normalized(self):
        v = type(self)(self._v)
        v.NormalizeInPlace()
        return v
    def IsZero(self): return self.LengthSqr() < 1e-12

class Vector2D(_Vec): _n = 2
class Vector4D(_Vec): _n = 4
class QAngle(_Vec): _n = 3
class RadianEuler(_Vec): _n = 3
class Quaternion(_Vec): _n = 4
class Vector(_Vec):
    _n = 3
    def Cross(self, o):
        a, b = self._v, list(o)
        return Vector(a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])

class Color(object):
    def __init__(self, r=0, g=0, b=0, a=255):
        if not isinstance(r, (int, float)):
            r, g, b, a = list(r)
        self._v = [int(r), int(g), int(b), int(a)]
    def SetColor(self, r, g, b, a=255): self._v = [int(r), int(g), int(b), int(a)]
    def r(self): return self._v[0]
    def g(self): return self._v[1]
    def b(self): return self._v[2]
    def a(self): return self._v[3]
    def __getitem__(self, i): return self._v[i]
    def __setitem__(self, i, x): self._v[i] = int(x)
    def __len__(self): return 4
    def __iter__(self): return iter(self._v)
    def __eq__(self, o): return isinstance(o, Color) and o._v == self._v
    def __repr__(self): return 'Color(%d, %d, %d, %d)' % tuple(self._v)

class DmeTime_t(object):
    # tenths of a millisecond; made from an int of those or from seconds
    def __init__(self, t=0):
        if isinstance(t, DmeTime_t):
            t = t._t
        self._t = int(round(t * 10000)) if isinstance(t, float) else int(t)
    def GetSeconds(self): return self._t / 10000.0
    def GetTenthsOfMS(self): return self._t
    def SetSeconds(self, s): self._t = int(round(s * 10000))
    def CurrentFrame(self, fps, mode=0): return int(round(self.GetSeconds() * float(getattr(fps, '_fps', fps))))
    def __add__(self, o): return DmeTime_t(self._t + DmeTime_t(o)._t)
    def __sub__(self, o): return DmeTime_t(self._t - DmeTime_t(o)._t)
    def __lt__(self, o): return self._t < DmeTime_t(o)._t
    def __le__(self, o): return self._t <= DmeTime_t(o)._t
    def __gt__(self, o): return self._t > DmeTime_t(o)._t
    def __ge__(self, o): return self._t >= DmeTime_t(o)._t
    def __eq__(self, o): return isinstance(o, DmeTime_t) and self._t == o._t
    def __repr__(self): return '%g' % self.GetSeconds()

class DmeFramerate_t(object):
    def __init__(self, fps=24): self._fps = float(fps)
    def GetFramesPerSecond(self): return self._fps

_CLASSES = {AT_COLOR: Color, AT_VECTOR2: Vector2D, AT_VECTOR3: Vector, AT_VECTOR4: Vector4D, AT_QANGLE: QAngle, AT_QUATERNION: Quaternion, AT_TIME: DmeTime_t}

def _type_of(x):
    if x is None or isinstance(x, Element): return AT_ELEMENT
    if isinstance(x, bool): return AT_BOOL
    if isinstance(x, int): return AT_INT
    if isinstance(x, float): return AT_FLOAT
    if isinstance(x, str): return AT_STRING
    for t, cls in _CLASSES.items():
        if isinstance(x, cls): return t
    if len(x) == 3: return AT_VECTOR3
    raise TypeError("can't store this in an element: " + str(x))

def _raw(x, t):
    if t == AT_ELEMENT:
        if x is not None and not isinstance(x, Element):
            raise TypeError('an element is needed here, not ' + str(x))
        return -1 if x is None else x._h
    if t == AT_TIME: return DmeTime_t(x)._t
    if t == AT_STRING: return str(x)
    if t in (AT_INT, AT_BOOL): return int(x)
    if t == AT_FLOAT: return float(x)
    return [float(i) for i in x]

def _value(x, t):
    if t == AT_ELEMENT: return _e(x)
    return _CLASSES[t](x) if t in _CLASSES else x


# ---------------------------------------------------------------- elements
class Array(object):
    def __init__(self, e, name, t):
        self._e, self._name, self._t = e, name, t
    def Count(self): return _c('count', self._e._h, self._name)
    def __len__(self): return self.Count()
    def count(self): return self.Count()
    def __getitem__(self, i):
        n = self.Count()
        if i < 0: i += n
        if i < 0 or i >= n: raise IndexError('%s has only %d entries' % (self._name, n))
        return _value(_c('get', self._e._h, self._name, i), self._t)
    def __setitem__(self, i, x): _c('set', self._e._h, self._name, self._t + _ARRAY, _raw(x, self._t), i)
    def __iter__(self): return iter([self[i] for i in range(self.Count())])
    def AddToTail(self, x): _c('insert', self._e._h, self._name, self._t, self.Count(), _raw(x, self._t))
    def AddToHead(self, x): _c('insert', self._e._h, self._name, self._t, 0, _raw(x, self._t))
    def InsertBefore(self, i, x): _c('insert', self._e._h, self._name, self._t, i, _raw(x, self._t))
    def append(self, x): self.AddToTail(x)
    def insert(self, i, x): self.InsertBefore(i, x)
    def Element(self, i): return self[i]
    def Get(self, i): return self[i]
    def Set(self, i, x): self[i] = x
    def Remove(self, i): _c('remove', self._e._h, self._name, i)
    def RemoveAll(self):
        while self.Count(): self.Remove(self.Count() - 1)
    def Find(self, x):
        for i in range(self.Count()):
            if self[i] == x: return i
        return -1
    def index(self, x): return self.Find(x)
    def remove(self, x):
        i = self.Find(x)
        if i >= 0: self.Remove(i)

class Attribute(object):
    def __init__(self, e, name): self._e, self._name = e, name
    def GetName(self): return self._name
    def GetValue(self): return self._e.GetValue(self._name)
    def GetValueString(self): return str(self.GetValue())
    def SetValue(self, x): self._e.SetValue(self._name, x)
    def GetOwner(self): return self._e
)SFMPY",
R"SFMPY(    def __getattr__(self, k): return getattr(self._e.GetValue(self._name), k)

def _e(h):
    return None if h is None or h < 0 else Element(h)

class Element(object):
    def __init__(self, h): object.__setattr__(self, '_h', h)
    def __eq__(self, o): return isinstance(o, Element) and o._h == self._h
    def __ne__(self, o): return not self.__eq__(o)
    def __hash__(self): return self._h
    def __repr__(self): return '<%s "%s">' % (self.GetTypeString(), self.GetName())
    def __str__(self): return self.__repr__()

    def __getattr__(self, k):
        if k == 'name': return self.GetName()
        t = _c('attrtype', self._h, k)
        if not t:
            raise AttributeError("%s has no '%s' (or this version of the filmmaker doesn't know it)" % (self.__repr__(), k))
        return self.GetValue(k)
    def __setattr__(self, k, x): self.SetValue(k, x)
    def GetValue(self, k, default=None):
        t = _c('attrtype', self._h, k)
        if not t: return default
        if t > _ARRAY: return Array(self, k, t - _ARRAY)
        return _value(_c('get', self._h, k), t)
    def SetValue(self, k, x):
        if k == 'name': return self.SetName(x)
        t = _c('attrtype', self._h, k)
        if t > _ARRAY or (not t and isinstance(x, (list, tuple, Array)) and not (len(x) == 3 and isinstance(x[0], float))):
            a = Array(self, k, t - _ARRAY if t else _type_of(x[0]))
            items = [i for i in x]
            a.RemoveAll()
            for i in items: a.AddToTail(i)
            return
        if not t: t = _type_of(x)
        _c('set', self._h, k, t, _raw(x, t))
    def AddAttribute(self, k, t=AT_FLOAT):
        now = _c('attrtype', self._h, k)
        if now and now != t: return None
        if not now: _c('addattr', self._h, k, t)
        return Attribute(self, k)
    def AddAttributeElement(self, k): return self.AddAttribute(k, AT_ELEMENT)
    def AddAttributeAsBool(self, k): return self.AddAttribute(k, AT_BOOL)
    def AddAttributeAsInt(self, k): return self.AddAttribute(k, AT_INT)
    def AddAttributeAsFloat(self, k): return self.AddAttribute(k, AT_FLOAT)
    def AddAttributeAsString(self, k): return self.AddAttribute(k, AT_STRING)
    def AddAttributeAsElement(self, k): return self.AddAttribute(k, AT_ELEMENT)
    def AddAttributeAsColor(self, k): return self.AddAttribute(k, AT_COLOR)
    def AddAttributeAsVector3(self, k): return self.AddAttribute(k, AT_VECTOR3)
    def GetAttribute(self, k): return Attribute(self, k) if self.HasAttribute(k) else None
    def HasAttribute(self, k, t=None): return _c('attrtype', self._h, k) != 0
    def RemoveAttribute(self, k): _c('delattr', self._h, k)
    def GetName(self): return _c('name', self._h)
    def SetName(self, n): _c('setname', self._h, n)
    def GetTypeString(self): return _c('type', self._h)
    def GetType(self): return _c('type', self._h)
    def GetFileId(self): return 0
    def GetId(self): return self._h
    def GetHandle(self): return self
    def SetValueFromString(self, k, x): self.SetValue(k, x)
    def Copy(self, *a): raise NotImplementedError('copying elements')

    # animation sets
    def GetRootControlGroup(self): return self.rootControlGroup
    def AddOperator(self, op): self.operators.AddToTail(op)
    def RemoveOperator(self, op): self.operators.remove(op)
    def FindControl(self, name):
        for c in self.controls:
            if c and c.GetName() == name: return c
        return None
    def FindOrAddControl(self, name, bTransform=False, bCreate=True):
        c = self.FindControl(name)
        if c is None:
            c = CreateElement('DmeTransformControl' if bTransform else 'DmElement', name)
            self.controls.AddToTail(c)
        return c
    def RemoveControl(self, c):
        if self.HasAttribute('rootControlGroup'):
            if isinstance(c, str): c = self.FindControl(c)
            g = _parent_group(c)
            if g: g.controls.remove(c)
        self.controls.remove(c)
    def FindOrAddControlGroup(self, parent, name):
        if isinstance(parent, str): parent, name = self.GetRootControlGroup(), parent
        if parent is None: parent = self.GetRootControlGroup()
        return parent.FindChildByName(name, False) or parent.CreateControlGroup(name)
    def FindControlGroup(self, name): return self.GetRootControlGroup().FindChildByName(name, True)
    def FindControlGroupForDag(self, dag): return _parent_group(dag.FindTransformControl()) or self.GetRootControlGroup()

    # control groups
    def CreateControlGroup(self, name):
        g = CreateElement('DmeControlGroup', name)
        self.children.AddToTail(g)
        _add_to_rig(g)
        return g
    def AddChild(self, x):
        if x is None: return
        if self.HasAttribute('transform'):
            _c('addchild', self._h, x._h)
            return
        p = _parent_group(x)
        if p: p.children.remove(x)
        self.children.AddToTail(x)
    def RemoveChild(self, x): self.children.remove(x)
    def AddControl(self, x):
        if x is None: return
        p = _parent_group(x)
        if p: p.controls.remove(x)
        self.controls.AddToTail(x)
    def FindChildByName(self, name, bRecursive=False, *a):
        for g in self.children:
            if g and g.GetName() == name: return g
        if bRecursive:
            for g in self.children:
                f = g.FindChildByName(name, True) if g else None
                if f: return f
        return None
    def HasChildGroup(self, name, bRecursive=False):
        if isinstance(name, Element): name = name.GetName()
        return self.FindChildByName(name, bRecursive) is not None
    def FindControlByName(self, name, bRecursive=False, *a):
        for c in self.controls:
            if c and c.GetName() == name: return c
        if bRecursive:
            for g in self.children:
                f = g.FindControlByName(name, True) if g else None
                if f: return f
        return None
    def MoveChildToBottom(self, g):
        if g is not None and self.children.Find(g) >= 0:
            self.children.remove(g)
            self.children.AddToTail(g)
    def MoveChildToTop(self, g):
        if g is not None and self.children.Find(g) >= 0:
            self.children.remove(g)
            self.children.AddToHead(g)
    def _set_all(self, k, x, bRecursive):
        self.SetValue(k, x)
        if bRecursive:
            for g in self.children: g._set_all(k, x, True)
    def SetGroupColor(self, c, bRecursive=False): self._set_all('groupColor', c, bRecursive)
    def SetControlColor(self, c, bRecursive=False): self._set_all('controlColor', c, bRecursive)
    def SetVisible(self, b): self.SetValue('visible', bool(b))
    def IsVisible(self): return bool(self.GetValue('visible', True))
    def SetSelectable(self, b): self.SetValue('selectable', bool(b))
    def IsSelectable(self): return bool(self.GetValue('selectable', True))
    def SetSnappable(self, b): self.SetValue('snappable', bool(b))
    def SetHidden(self, b): self.SetValue('hidden', bool(b))
    def SetSnap(self, b): self.SetValue('snap', bool(b))
    def SetPivotOffset(self, v): self.SetValue('pivotOffset', v)
    def GetControlGroup(self): return _parent_group(self)

    # objects in the scene
    def FindTransformControl(self): return _e(_c('control', self._h))
    def GetTransform(self): return self.transform
    def GetChildCount(self): return self.children.Count()
    def GetChild(self, i): return self.children[i]
    def GetParent(self): return _e(_c('parent', self._h))
    def GetAbsPosition(self, out=None):
        v = Vector(_c('world', self._h)[:3])
        if out is not None: out.Init(v)
        return v
    def GetAbsOrientation(self, out=None):
        q = Quaternion(_c('world', self._h)[3:])
        if out is not None: out.Init(q)
        return q
    def SetAbsPosition(self, v): _c('setworld', self._h, list(v) + [0, 0, 0, 1], True, False)
    def FindAttachment(self, name):
        a = _c('attachment', self._h, name)
        return a[0] if a else 0
)SFMPY",
R"SFMPY(    def ComputeAttachmentPosition(self, name):
        a = _c('attachment', self._h, name)
        return Vector(a[2:5]) if a else Vector(0, 0, 0)
    def GetModelName(self): return self.modelName
    def GetBodyPartCount(self): return len(_c('bodyparts', self._h)) // 2
    def GetBodyPart(self, i): return _BodyPart(self._h, i)
    def GetSkinCount(self): return _c('skins', self._h)

    # rigs and operators
    def AddElement(self, e, animSet=None): _c('addtorig', (animSet or GetCurrentAnimationSet())._h, e._h)
    def HideControlGroup(self, g, *a):
        if g is not None: _c('hidegroup', self._h, g._h)
    def FindWeightControl(self): return _e(_c('weightcontrol', self._h))
    def SetSlave(self, dag):
        s = CreateElement('DmeConstraintSlave', dag.GetName())
        s.SetValue('target', dag)
        self.SetValue('slave', s)
    def AddAxis(self, axis, angle=0.0):
        self.axies.AddToTail(axis)
        self.rotations.AddToTail(float(angle))
        return self.rotations.Count() - 1
    def DisconnectTransformChannels(self): pass     # operators always run after the channels
    def ReconnectTransformChannels(self): pass
    def SetInput(self, e, attr, index=0):
        if self.HasAttribute('fromElement') or self.GetType() == 'DmeChannel':
            self.fromElement, self.fromAttribute, self.fromIndex = e, attr, index
        else:
            self.SetValue('input', _reference(e, attr, index))
    def AddOutput(self, e, attr, index=0): self.outputs.AddToTail(_reference(e, attr, index))
    def SetOutput(self, e, attr, index=0): self.toElement, self.toAttribute, self.toIndex = e, attr, index
    def GetToElement(self): return self.toElement
    def GetFromElement(self): return self.fromElement
    def SetMode(self, m): self.SetValue('mode', int(m))
    def SetLog(self, log): self.SetValue('log', log)
    def GetLog(self): return self.log
    def CreateLog(self, t=AT_FLOAT):
        names = {AT_FLOAT: 'DmeFloatLog', AT_VECTOR3: 'DmeVector3Log', AT_QUATERNION: 'DmeQuaternionLog', AT_BOOL: 'DmeBoolLog', AT_INT: 'DmeIntLog', AT_COLOR: 'DmeColorLog', AT_VECTOR2: 'DmeVector2Log'}
        self.SetValue('log', CreateElement(names[t], names[t][3:-3].lower() + ' log'))
        return self.log

    # logs
    def _layer(self): return self.layers[self.layers.Count() - 1]
    def GetKeyCount(self): return self._layer().times.Count()
    def GetKeyTime(self, i): return self._layer().times[i]
    def GetKeyValue(self, i): return self._layer().GetValue('values')[i]
    def SetKey(self, t, x, *a): _c('setkey', self._h, DmeTime_t(t)._t, _raw(x, _type_of(self._layer_zero(x))))
    def _layer_zero(self, x):
        t = _c('attrtype', self._layer()._h, 'values') - _ARRAY
        return float(x) if t == AT_FLOAT else x
    def InsertKey(self, t, x, *a): self.SetKey(t, x)
    def ClearKeys(self):
        l = self._layer()
        l.times.RemoveAll()
        l.GetValue('values').RemoveAll()

    # shots
    def FindTrackGroup(self, name):
        for g in self.trackGroups:
            if g.GetName() == name: return g
        return None
    def FindOrAddTrackGroup(self, name): return self.FindTrackGroup(name)
    def FindOrAddTrack(self, name, *a):
        for t in self.tracks:
            if t.GetName() == name: return t
        return None
    def FindTrack(self, name): return self.FindOrAddTrack(name)
    def FindNamedClip(self, name):
        for c in self.children:
            if c.GetName() == name: return c
        return None
    def GetStartTime(self): return self.timeFrame.start
    def GetDuration(self): return self.timeFrame.duration

class _BodyPart(object):
    def __init__(self, h, i):
        self._name = _c('bodypartname', h, i)
        self.base, self.nummodels = [int(k) for k in _c('bodyparts', h)[i * 2:i * 2 + 2]]
    def pszName(self): return self._name

def _reference(e, attr, index):
    r = CreateElement('DmeAttributeReference', '')
    r.element, r.attributeName, r.attributeIndex = e, attr, int(index or 0)
    return r

def _parent_group(x):
    return _e(_c('parentgroup', x._h)) if x is not None else None

def CreateElement(t, name='', fileid=0, *a): return _e(_c('new', t, str(name)))


# ---------------------------------------------------------------- sfm
_sel, _stack, _mode, _rig = [], [], ['record'], [None]

def _norm(kw):
    # keyword arguments aren't case sensitive about spaces like "refObject"
    return kw

def GetCurrentShot(): return _e(_c('shot'))
def GetCurrentAnimationSet(): return _e(_c('animset'))
def SetCurrentAnimationSet(a): _c('useanimset', a._h)
def GetCurrentRig(): return _rig[0]
def SetOperationMode(m): _mode[0] = m.lower()
def GetOperationMode(): return _mode[0]
def Msg(*a): print(' '.join([str(i) for i in a]).rstrip('\n'))
def ErrMsg(*a): Msg(*a)

def FindDag(name): return _e(_c('finddag', name))
def _dag(x):
    if x is None: raise ValueError('no object given')
    if isinstance(x, Element): return x
    d = FindDag(x)
    if d is None: raise ValueError('there is no object or bone called "%s"' % x)
    return d

def SelectDag(x):
    d = _dag(x)
    if d in _sel: _sel.remove(d)
    _sel.append(d)
def Select(*names):
    for n in names: SelectDag(n)
def DeselectDag(x):
    d = _dag(x)
    if d in _sel: _sel.remove(d)
def SelectAll():
    del _sel[:]
    _sel.extend([_e(int(h)) for h in _c('dags')])
def ClearSelection(): del _sel[:]
def PushSelection():
    _stack.append(_sel[:])
    del _sel[:]
def PopSelection():
    _sel[:] = _stack.pop() if _stack else []
def FirstSelectedDag(): return _sel[0] if _sel else None
def NextSelectedDag(prev=None):
    i = _sel.index(prev) + 1 if prev in _sel else 0
    return _sel[i] if i < len(_sel) else None
def GetSelectedDags(): return _sel[:]

def _ids(names=()):
    return [_dag(n)._h for n in names] if names else [d._h for d in _sel]

def _commit(ids):
    # Anything but "Pass" goes into the animation
    if _mode[0] not in ('pass', 'pass-through', 'passthrough', 'off'):
        _c('write', ids)

def SetReferencePose(*names):
    i = _ids(names)
    _c('refpose', i)
    _commit(i)
def SetDefault(*names): _c('setdefault', _ids(names))
def GenerateSamples(*names, **kw): _c('bake', _ids(names))
def RemoveConstraints(*names): _c('unconstrain', _ids(names))
def SetDefaultPose(*names): SetReferencePose(*names)

def _space(kw, h):
    # the transform positions and angles are relative to; None for the world
    s = str(kw.get('space', 'world')).lower()
    if s == 'refobject':
        ref = kw.get('refObject', kw.get('refobject'))
        return _c('world', _dag(ref)._h)
    if s == 'parent': return _c('parentworld', h)
    if s in ('object', 'local', 'self'): return _c('world', h)
    return None

def GetPosition(*names, **kw):
    h = _ids(names)[0]
    w, s = _c('world', h), _space(kw, h)
    return (_c('concat', _c('inverse', s), w) if s else w)[:3]
def GetRotation(*names, **kw):
    h = _ids(names)[0]
    w, s = _c('world', h), _space(kw, h)
    return _c('toeuler', (_c('concat', _c('inverse', s), w) if s else w)[3:])

def Move(x, y, z, *names, **kw):
    ids = _ids(names)
    relative = kw.get('relative', str(kw.get('space', '')).lower() == 'object')
    for h in ids:
        w, s = _c('world', h), _space(kw, h)
        if relative:
            d = _c('concat', [0, 0, 0] + s[3:], [x, y, z, 0, 0, 0, 1])[:3] if s else [x, y, z]
            p = [w[i] + d[i] for i in range(3)]
        else:
            p = _c('concat', s, [x, y, z, 0, 0, 0, 1])[:3] if s else [x, y, z]
        _c('setworld', h, p + w[3:], True, False)
    _commit(ids)

def Rotate(x, y, z, *names, **kw):
    ids = _ids(names)
    relative = kw.get('relative', str(kw.get('space', '')).lower() == 'object')
    r = [0, 0, 0] + _c('fromeuler', [x, y, z])
    for h in ids:
        w, s = _c('world', h), _space(kw, h)
        s = [0, 0, 0] + s[3:] if s else [0, 0, 0, 0, 0, 0, 1]
        if relative:
            # turn around the axes of that space
            t = _c('concat', _c('concat', _c('concat', s, r), _c('inverse', s)), [0, 0, 0] + w[3:])
)SFMPY",
R"SFMPY(        else:
            t = _c('concat', s, r)
        _c('setworld', h, w[:3] + t[3:], False, True)
    _commit(ids)

def CreateRigHandle(name, pos=(0, 0, 0), rot=(0, 0, 0), posControl=True, rotControl=True, group=None, animSet=None, **kw):
    a = animSet or GetCurrentAnimationSet()
    h = _e(_c('handle', a._h, name, list(pos) + _c('fromeuler', list(rot)), bool(posControl), bool(rotControl)))
    if group is not None: group.AddControl(h.FindTransformControl())
    return h
def CreateDag(name, pos=(0, 0, 0), rot=(0, 0, 0), animSet=None, **kw): return CreateRigHandle(name, pos, rot, animSet=animSet)

def CreateAttachmentHandle(name, *a, **kw):
    s = GetCurrentAnimationSet()
    m = s.GetValue('gameModel')
    at = _c('attachment', m._h, name) if m else None
    if not at:
        print('The model has no attachment "%s"' % name)
        return None
    h = _e(_c('handle', s._h, name, at[2:], True, True))
    _c('reparent', h._h, int(at[1]), False, True)
    return h

def Parent(*names, **kw):
    keepworld = kw.get('maintainWorldPos', True)
    logs = kw.get('logMode', REPARENT_LOGS_MAINTAIN_WORLD)
    d = [_dag(n) for n in names] if names else _sel[:]
    if kw.get('world', False):
        for c in d: _c('reparent', c._h, _c('scene'), logs != REPARENT_LOGS_OVERWRITE, bool(keepworld))
        return
    for c in d[:-1]: _reparent(c, d[-1], logs, keepworld)
def _reparent(c, p, logs, keepworld):
    if logs == REPARENT_LOGS_OVERWRITE:
        _c('reparent', c._h, p._h, False, bool(keepworld))
    else:
        _c('reparent', c._h, p._h, True, logs == REPARENT_LOGS_MAINTAIN_WORLD)

def _constraint(kind, names, kw):
    d = [_dag(n) for n in names] if names else _sel[:]
    end = pole = -1
    vec = [0, 0, 0]
    if kind == 4:
        if len(d) < 3: raise ValueError('IKConstraint needs a target, the first and the last joint')
        end, d = d[-1]._h, d[:-1]
        pv = kw.get('pvTarget')
        if pv is not None: pole = _dag(pv)._h
        vec = list(kw.get('poleVector', (1, 0, 0)))
    if len(d) < 2: raise ValueError('a constraint needs at least a target and an object')
    t = _e(_c('constraint', GetCurrentAnimationSet()._h, kind, [i._h for i in d[:-1]], d[-1]._h, end, pole, vec,
              bool(kw.get('mo', False)), float(kw.get('w', kw.get('weight', 1.0))), bool(kw.get('controls', True))))
    if t is None: print('Could not constrain "%s"' % d[-1].GetName())
    group = kw.get('group')
    if t is not None and group is not None: group.AddControl(t.FindWeightControl())
    return t
def PointConstraint(*names, **kw): return _constraint(0, names, kw)
def OrientConstraint(*names, **kw): return _constraint(1, names, kw)
def ParentConstraint(*names, **kw): return _constraint(2, names, kw)
def AimConstraint(*names, **kw): return _constraint(3, names, kw)
def IKConstraint(*names, **kw): return _constraint(4, names, kw)

def BeginRig(name, bDetachExisting=False, **kw):
    a = GetCurrentAnimationSet()
    if _c('rigof', a._h) >= 0:
        if not bDetachExisting:
            print('"%s" already has a rig. Detach it first.' % a.GetName())
            return None
        _c('detachrig', a._h)
    _rig[0] = _e(_c('beginrig', a._h, name))
    return _rig[0]
def EndRig(*a):
    _c('endrig')
    _rig[0] = None
def DetachRig(*a): _c('detachrig', GetCurrentAnimationSet()._h)
def _add_to_rig(e):
    if _rig[0] is not None and e is not None: _rig[0].AddElement(e)

def CreateDisplaySet(name): return CreateElement('DmeDisplaySet', name)
def AddControlToDisplaySet(control, displaySet): pass
def CreateModel(path): return _e(_c('model', path))
def CreateAnimationSet(name, target=None, **kw):
    if target is None: raise NotImplementedError('animation sets without an object')
    return _e(_c('newanimset', name, target._h))

sfm = _host.module('sfm')
for _k in ('GetCurrentShot GetCurrentAnimationSet SetCurrentAnimationSet GetCurrentRig SetOperationMode GetOperationMode Msg ErrMsg FindDag SelectDag Select DeselectDag '
           'SelectAll ClearSelection PushSelection PopSelection FirstSelectedDag NextSelectedDag GetSelectedDags SetReferencePose SetDefault SetDefaultPose GenerateSamples '
           'RemoveConstraints GetPosition GetRotation Move Rotate CreateRigHandle CreateDag CreateAttachmentHandle Parent PointConstraint OrientConstraint '
           'ParentConstraint AimConstraint IKConstraint BeginRig EndRig DetachRig CreateDisplaySet AddControlToDisplaySet CreateModel CreateAnimationSet').split():
    setattr(sfm, _k, globals()[_k])


# ---------------------------------------------------------------- vs
REPARENT_LOGS_NONE, REPARENT_LOGS_MAINTAIN_LOCAL, REPARENT_LOGS_MAINTAIN_WORLD, REPARENT_LOGS_OVERWRITE = 0, 1, 2, 3

class _Math(object):
    def VectorAdd(self, a, b, out): out.Init(a + b)
    def VectorSubtract(self, a, b, out): out.Init(a - b)
    def VectorScale(self, a, f, out): out.Init(a * f)
    def VectorCopy(self, a, out): out.Init(a)
    def VectorNormalize(self, a): return a.NormalizeInPlace()
    def DotProduct(self, a, b): return a.Dot(b)
    def CrossProduct(self, a, b, out): out.Init(a.Cross(b))
class _AnimUtils(object):
    def ReParentDagNode(self, c, p, bMaintainWorldPos=True, nLogMode=REPARENT_LOGS_MAINTAIN_WORLD): _reparent(c, p, nLogMode, bMaintainWorldPos)
class _DmeUtils(object):
    CDmAnimUtils = _AnimUtils()
    DagList = list
class _DataModel(object):
    def __getattr__(self, k): return lambda *a: None
    def CreateElement(self, t, name='', fileid=0): return CreateElement(t, name)

vs = _host.module('vs')
for _k in ('Vector Vector2D Vector4D QAngle RadianEuler Quaternion Color DmeTime_t DmeFramerate_t CreateElement REPARENT_LOGS_NONE REPARENT_LOGS_MAINTAIN_LOCAL '
           'REPARENT_LOGS_MAINTAIN_WORLD REPARENT_LOGS_OVERWRITE AT_ELEMENT AT_INT AT_FLOAT AT_BOOL AT_STRING AT_VOID AT_TIME AT_COLOR AT_VECTOR2 AT_VECTOR3 '
           'AT_VECTOR4 AT_QANGLE AT_QUATERNION AT_VMATRIX').split():
    setattr(vs, _k, globals()[_k])
for _i, _k in enumerate('ELEMENT INT FLOAT BOOL STRING VOID TIME COLOR VECTOR2 VECTOR3 VECTOR4 QANGLE QUATERNION VMATRIX'.split()):
    setattr(vs, 'AT_%s_ARRAY' % _k, _i + 1 + _ARRAY)
vs.mathlib = _Math()
vs.dmeutils = _DmeUtils()
vs.g_pDataModel = _DataModel()
vs.movieobjects = vs
vs.datamodel = vs
vs.DMECLIP_CHANNEL, vs.DMECLIP_SOUND, vs.DMECLIP_FX, vs.DMECLIP_FILM = 0, 1, 2, 3
vs.CM_OFF, vs.CM_PASS, vs.CM_RECORD, vs.CM_PLAY = 0, 1, 2, 3


# ---------------------------------------------------------------- sfmUtils
def _u_FindFirstDag(names, bRequired=False):
    for n in names:
        d = FindDag(n)
        if d is not None: return d
    if bRequired: raise ValueError('This model has none of these bones: ' + ', '.join(names))
    return None
def _u_GetDagFromNameOrObject(x, bCheckResult=True):
    if isinstance(x, str) and not bCheckResult: return FindDag(x)
    return _dag(x)
def _u_AddAttributeToElement(e, name, t, x):
    a = e.AddAttribute(name, t)
    if a is not None: a.SetValue(x)
    return a
def _u_AddElementToRig(e, animSet=None): _add_to_rig(e)
def _u_Parent(c, p, nLogMode=REPARENT_LOGS_OVERWRITE, bMaintainWorldPos=True):
    if c is not None: _reparent(_dag(c), _dag(p), nLogMode, bMaintainWorldPos)
def _u_ParentMaintainWorld(c, p): _u_Parent(c, p, REPARENT_LOGS_MAINTAIN_WORLD, True)
def _u_Match(node, target):
    w = _c('world', _dag(target)._h)
    h = _dag(node)._h
    _c('setworld', h, w, True, True)
    _commit([h])
def _u_CreateHandleAt(name, target, bPosControl=True, bRotControl=True):
    d = _dag(target)
    return CreateRigHandle(name, GetPosition(d), GetRotation(d), bPosControl, bRotControl)
def _u_CreateHandleRelativeTo(name, target, x, y, z, bPosControl=True, bRotControl=True):
    p = GetPosition(target)
    return CreateRigHandle(name, [p[0] + x, p[1] + y, p[2] + z], GetRotation(target), bPosControl, bRotControl)
def _u_CreateConstrainedHandle(name, target, bPosControl=True, bRotControl=True, bCreateControls=True):
    if target is None: return None
    d = _dag(target)
    h = _u_CreateHandleAt(name, d, bPosControl, bRotControl)
)SFMPY",
R"SFMPY(    PointConstraint(d, h, mo=False, controls=bCreateControls)
    OrientConstraint(d, h, mo=False, controls=bCreateControls)
    return h
def _u_CreateOffsetHandle(name, target, offset, bPosControl=True, bRotControl=True, refSpaceDag=None, bCreateControls=True):
    d = _dag(target)
    o = list(offset)
    if refSpaceDag is not None: o = _c('concat', [0, 0, 0] + _c('world', _dag(refSpaceDag)._h)[3:], o + [0, 0, 0, 1])[:3]
    p = GetPosition(d)
    h = CreateRigHandle(name, [p[i] + o[i] for i in range(3)], GetRotation(d), bPosControl, bRotControl)
    ParentConstraint(d, h, mo=True, controls=bCreateControls)
    return h
def _u_CreatePointOrientConstraint(target, slave, bCreateControls=True, group=None):
    if target is None or slave is None: return
    for f in (PointConstraint, OrientConstraint): f(target, slave, controls=bCreateControls, group=group)
def _u_CreateWeightedConstraint(a, b, slave, weight):
    for t, w in ((a, 1 - weight), (b, weight)):
        PointConstraint(t, slave, w=w, mo=False)
        OrientConstraint(t, slave, w=w, mo=True)
def _u_CreateAttachmentHandleInGroup(name, group):
    h = CreateAttachmentHandle(name)
    if h is not None and group is not None: group.AddControl(h.FindTransformControl())
    return h
def _u_BuildArmLeg(pv, target, start, end, constrainEnd, group=None):
    IKConstraint(target, start, end, pvTarget=_dag(pv), mo=True, group=group)
    if constrainEnd: OrientConstraint(target, end, mo=True, group=group)
def _u_FindChildControlGroup(g, name, bRecursive=False): return g.FindChildByName(name, bRecursive)
def _u_MoveControlGroup(name, old, new):
    g = old.FindChildByName(name, False)
    if g is not None: return new.AddChild(g)
    c = old.FindControlByName(name, False)
    if c is not None: new.AddControl(c)
def _u_AddDagControlsToGroup(group, *dags):
    if group is not None:
        for d in dags:
            if d is not None: group.AddControl(d.FindTransformControl())
def _u_SetControlGroupColor(g, c):
    if g is not None:
        g.SetGroupColor(c, True)
        g.SetControlColor(Color(max(c.r() - 40, 0), max(c.g() - 40, 0), max(c.b() - 40, 0)), True)
def _u_SetControlGroupColorByName(name, root, c): _u_SetControlGroupColor(root.FindChildByName(name, True), c)
def _u_GetChannelsClipForAnimSet(animSet, shot): return shot.FindTrackGroup('channelTrackGroup').FindOrAddTrack('animSetEditorChannels').FindNamedClip(animSet.GetName())
def _u_CreateChannel(name, t, default, animSet, shot=None):
    c = _e(_c('channel', animSet._h, name, t, _raw(default, t)))
    _add_to_rig(c)
    return c
def _u_CreateControlAndChannel(name, t, x, animSet, shot=None):
    c = animSet.FindOrAddControl(name, False)
    _add_to_rig(c)
    _u_AddAttributeToElement(c, 'value', t, x)
    _u_AddAttributeToElement(c, 'defaultValue', t, x)
    ch = _u_CreateChannel(name + '_channel', t, x, animSet, shot)
    c.SetValue('channel', ch)
    ch.SetInput(c, 'value')
    return c
def _operator(kind, name, animSet):
    o = CreateElement(kind, name)
    animSet.AddOperator(o)
    _add_to_rig(o)
    return o
def _u_CreateConnection(name, e, attr, animSet):
    o = _operator('DmeConnectionOperator', name, animSet)
    o.SetInput(e, attr)
    return o
def _u_CreateExpression(name, expr, animSet):
    o = _operator('DmeExpressionOperator', name, animSet)
    o.expr = expr
    return o
def _u_CreateRotationConstraint(name, axis, slave, animSet):
    o = _operator('DmeRigRotationConstraintOperator', name, animSet)
    o.SetSlave(_dag(slave))
    o.AddAxis(axis)
    return o
def _u_CreateControlledValue(name, attr, t, x, animSet, shot=None):
    c = _u_CreateControlAndChannel(name, t, x, animSet, shot)
    v = CreateElement('DmElement', name + '_value')
    _u_AddAttributeToElement(v, attr, t, x)
    c.channel.SetOutput(v, attr)
    _add_to_rig(v)
    return c, v
def _u_SelectChildren(d):
    for c in d.children: SelectDag(c)
def _u_SelectDagList(dags):
    for d in dags:
        if d is not None: SelectDag(d)
def _u_AddControlsInGroupToDisplaySet(g, s): pass
def _u_AddControlGroupsToDisplaySet(names, s): pass
def _u_CreateDisplaySetWithControlGroups(name, groups, bHidden=False, bSnap=False):
    # Display sets are only a way to show and hide; hiding is done on the groups themselves
    root = GetCurrentAnimationSet().GetRootControlGroup()
    for n in groups:
        g = root.FindChildByName(n, True)
        if g is not None and bHidden: g.SetVisible(False)
    return CreateDisplaySet(name)
def _u_CreateModelAnimationSet(name, path):
    m = CreateModel(path)
    return CreateAnimationSet(name, target=m) if m is not None else None

sfmUtils = _host.module('sfmUtils')
for _k in list(globals().keys()):
    if _k.startswith('_u_'): setattr(sfmUtils, _k[3:], globals()[_k])


# ---------------------------------------------------------------- the rest of what scripts import
sfmApp = _host.module('sfmApp')
sfmApp.HasDocument = lambda: True
sfmApp.GetDocumentRoot = lambda: _e(_c('root'))
sfmApp.GetMovie = lambda: _e(_c('movie'))
sfmApp.GetShotAtCurrentTime = lambda *a: GetCurrentShot()
sfmApp.GetHeadTimeInSeconds = lambda: _c('time') / 10000.0
sfmApp.GetHeadTimeInFrames = lambda: int(round(_c('time') / 10000.0 * _c('fps')))
sfmApp.GetFramesPerSecond = lambda: _c('fps')
sfmApp.ProcessEvents = lambda *a: None
sfmApp.Version = lambda: '64-bit'
sfmApp.ExecuteGameCommand = lambda s: print(s[5:] if s.startswith('echo ') else 'Not run: ' + s)

class _Missing(object):
    def __init__(self, what): object.__setattr__(self, '_what', what)
    def __getattr__(self, k):
        if k in ('__name__', '__path__'): raise AttributeError(k)
        return _Missing(self._what + '.' + k)
    def __call__(self, *a, **kw): raise NotImplementedError(self._what + " isn't available. Scripts that open windows of their own don't work in this version.")

class _Random(object):
    def random(self): return _c('random')
    def uniform(self, a, b): return a + (b - a) * _c('random')
    def randint(self, a, b): return min(a + int(_c('random') * (b - a + 1)), b)
    def randrange(self, a, b=None):
        if b is None: a, b = 0, a
        return self.randint(a, b - 1)
    def choice(self, s): return s[self.randint(0, len(s) - 1)]
    def shuffle(self, s):
        for i in range(len(s) - 1, 0, -1):
            j = self.randint(0, i)
            s[i], s[j] = s[j], s[i]
    def seed(self, *a): pass
class _Types(object):
    StringType, IntType, FloatType, ListType, TupleType, DictType, BooleanType, NoneType, FunctionType = str, int, float, list, tuple, dict, bool, type(None), type(CreateElement)
    LongType, UnicodeType = int, str
    StringTypes = (str,)
class _String(object):
    ascii_lowercase = lowercase = 'abcdefghijklmnopqrstuvwxyz'
    ascii_uppercase = uppercase = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ'
    ascii_letters = letters = lowercase + uppercase
    digits = '0123456789'
    whitespace = ' \t\n\r'
    def lower(self, s): return s.lower()
    def upper(self, s): return s.upper()
    def replace(self, s, a, b): return s.replace(a, b)
    def split(self, s, *a): return s.split(*a)
    def join(self, l, sep=' '): return sep.join(l)
    def find(self, s, x): return s.find(x)
class _Path(object):
    def basename(self, p): return p.replace('\\', '/').split('/')[-1]
    def dirname(self, p): return '/'.join(p.replace('\\', '/').split('/')[:-1])
    def join(self, *a): return '/'.join(a)
    def splitext(self, p):
        i = p.rfind('.')
        return (p[:i], p[i:]) if i > p.replace('\\', '/').rfind('/') else (p, '')
    def exists(self, p): return False
    def expanduser(self, p): return p
    def expandvars(self, p): return p
    def abspath(self, p): return p
    def normpath(self, p): return p
    def isfile(self, p): return False
    def isdir(self, p): return False
class _Os(object):
    path, sep, name, environ = _Path(), '\\', 'nt', {}
    def __getattr__(self, k): return _Missing('os.' + k)
class _Time(object):
    def time(self): return _c('clock')
    def clock(self): return _c('clock')
)SFMPY",
R"SFMPY(    def sleep(self, t): pass
class _Copy(object):
    def copy(self, x): return type(x)(x)
    def deepcopy(self, x):
        if isinstance(x, list): return [self.deepcopy(i) for i in x]
        if isinstance(x, dict): return dict([(k, self.deepcopy(v)) for k, v in x.items()])
        return x

class _Web(object):
    def open(self, url, *a): print('See ' + url)
    def open_new_tab(self, url): self.open(url)

class _Ast(object):
    def literal_eval(self, s): return eval(s)

def _module(name, o):
    # A real one, so that "from x import *" works
    m = _host.module(name)
    for k in dir(o):
        if not k.startswith('_'): setattr(m, k, getattr(o, k))
    return m

_mods = {'sfm': sfm, 'vs': vs, 'sfmUtils': sfmUtils, 'sfmApp': sfmApp, 'random': _module('random', _Random()), 'types': _module('types', _Types()), 'ast': _Ast(), 'webbrowser': _Web(), 'string': _module('string', _String()), 'os': _Os(), 'os.path': _Path(),
         'time': _Time(), 'copy': _Copy(), 'PySide': _Missing('PySide'), 'PySide.QtCore': _Missing('PySide.QtCore'), 'PySide.QtGui': _Missing('PySide.QtGui'),
         'vs.dmeutils': vs.dmeutils, 'vs.mathlib': vs.mathlib, 'vs.movieobjects': vs, 'vs.datamodel': vs, 'traceback': _Missing('traceback'), 'subprocess': _Missing('subprocess'), 'shutil': _Missing('shutil'), 'glob': _Missing('glob'), 're': _Missing('re'), 'sfmClipEditor': _Missing('sfmClipEditor')}
for _k in _mods: sys.modules[_k] = _mods[_k]

def _exc(x, *a):
    # Python 2 scripts raise plain strings
    if isinstance(x, str): return Exception(x)
    return x(*a) if a else x
def _cmp(a, b): return (a > b) - (a < b)
def _no_files(*a, **kw): raise OSError('scripts have no access to files')
def _reduce(f, s, *a):
    s = list(a) + list(s)
    r = s[0]
    for i in s[1:]: r = f(r, i)
    return r
for _k, _v in (('sfm', sfm), ('vs', vs), ('sfmUtils', sfmUtils), ('sfmApp', sfmApp), ('_exc', _exc), ('xrange', range), ('unicode', str), ('basestring', str), ('long', int), ('cmp', _cmp), ('reduce', _reduce), ('IOError', OSError), ('open', _no_files)):
    setattr(builtins, _k, _v)

for _h in _c('selected'): _sel.append(_e(int(_h)))

)SFMPY",
};
