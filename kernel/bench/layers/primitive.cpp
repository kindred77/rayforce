#include "duckdb.hpp"
#include "duckdb/common/vector/flat_vector.hpp"
#include "duckdb/common/vector_operations/binary_executor.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"
using namespace duckdb;
extern "C" void primitive(double *a,double *b,double *out,int64_t *idx,int len,int reps,int gather) {
    Vector x(LogicalType::DOUBLE,(data_ptr_t)a,len), y(LogicalType::DOUBLE,(data_ptr_t)b,len);
    Vector z(LogicalType::DOUBLE,(data_ptr_t)out,len);
    SelectionVector sel(len);
    for(int i=0;i<len;i++) sel.set_index(i,idx[i]);
    for(int r=0;r<reps;r++) {
        if(gather) VectorOperations::Copy(x,z,sel,len,0,0);
        else BinaryExecutor::Execute<double,double,double>(x,y,z,len,[](double p,double q){return p*q;});
        __asm__ volatile(""::"r"(out):"memory");
    }
}
