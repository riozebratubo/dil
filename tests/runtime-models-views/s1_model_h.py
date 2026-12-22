import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/runtime/dil_model.h')
p.rep(r'''template <class Row>
int count_of(const Model<Row>* m)
{
    return m ? m->count() : 0;
}''', r'''template <class Row>
int count_of(const Model<Row>* m)
{
    return m ? m->count() : 0;
}

// A model a component holds, as the pointer a model<T> value is. The
// pointer is not const because a model<T> property's is not: generated code
// only ever reads through it.
template <class Row>
Model<Row>* model_ptr(const Model<Row>& m)
{
    return const_cast<Model<Row>*>(&m);
}''')
p.rep(r'''template <class Row>
class ArrayModel : public Model<Row>
{
public:
    ArrayModel(const Row* rows, int n) : rows_(rows), n_(n) {}

    int count() const override { return n_; }
    const Row& row(int i) const override { return rows_[i]; }

private:
    const Row* rows_;
    int        n_;
};''', r'''template <class Row>
class ArrayModel : public Model<Row>
{
public:
    ArrayModel() = default;
    ArrayModel(const Row* rows, int n) : rows_(rows), n_(n) {}

    // Set once, before anything reads it: a component points its ListModel at
    // rows that are only built the first time they are asked for.
    void point_at(const Row* rows, int n)
    {
        rows_ = rows;
        n_    = n;
    }

    int count() const override { return n_; }
    const Row& row(int i) const override { return rows_[i]; }

private:
    const Row* rows_ = nullptr;
    int        n_    = 0;
};''')
p.save()
