import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
h = Patch('dil/runtime/dil_model.h')
h.rep(r'''    // Follows `m`, which may be null. A model other than the one followed so
    // far queues a reset; the same one does nothing.
    void follow(ModelBase* m);''', r'''    // Follows `m`, which may be null. A model other than the one followed so
    // far queues a reset and says so; the same one does nothing.
    bool follow(ModelBase* m);''')
h.save()
c = Patch('dil/runtime/dil_model.cpp')
c.rep(r'''void ModelQueue::follow(ModelBase* m)
{
    if (m == model_)
        return;
    if (model_)
        model_->unlisten(this);
    model_ = m;
    if (model_)
        model_->listen(this);
    model_reset();
}''', r'''bool ModelQueue::follow(ModelBase* m)
{
    if (m == model_)
        return false;
    if (model_)
        model_->unlisten(this);
    model_ = m;
    if (model_)
        model_->listen(this);
    model_reset();
    return true;
}''')
c.save()
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''            case 'm':
                // A different model starts the copies again; the same one does
                // nothing, its notices having said what changed.
                return n + "_q_.follow(" + ex(*rep.repeat_model, member) + ");";
            case 'v':
                return "{ auto v_ = " + ex(*rep.repeat_model, member) + "; if (v_ != " + n +
                       "_own_.rows()) " + n + "_own_.assign(std::move(v_)); }";''', r'''            case 'm':
                // A different model starts the copies again, here and now --
                // nothing is running but the recompute, and a copy made here
                // is recomputed below -- and the same one does nothing, its
                // notices having said what changed.
                return "if (" + n + "_q_.follow(" + ex(*rep.repeat_model, member) + ")) dil_" + n +
                       "_apply_();";
            case 'v':
                return "{ auto v_ = " + ex(*rep.repeat_model, member) + "; if (v_ != " + n +
                       "_own_.rows()) { " + n + "_own_.assign(std::move(v_)); dil_" + n + "_apply_(); } }";''')
e.save()
