"""A fresh command takes the blend mode push_blend() set, as it
takes the sampler and the variant; and the command end_layer leaves open after
a layer is drawn back does too."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.cpp', [
("""        n.sampler    = cur_sampler_;
        n.idx_offset = (uint32_t)idx_.size();
        cmds_.push_back(n);
    };""",
 """        n.sampler    = cur_sampler_;
        n.blend      = cur_blend_;
        n.idx_offset = (uint32_t)idx_.size();
        cmds_.push_back(n);
    };"""),
("""    next.pass = pass_stack_.empty() ? 0 : pass_stack_.back();
    next.idx_offset = (uint32_t)idx_.size();""",
 """    next.pass = pass_stack_.empty() ? 0 : pass_stack_.back();
    next.blend = cur_blend_;
    next.idx_offset = (uint32_t)idx_.size();"""),
])
print('ok')
