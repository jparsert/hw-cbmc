#ifndef VRS_PRODUCT_H
#define VRS_PRODUCT_H
#include <ebmc/ebmc_properties.h>

#include "native.h"
namespace native
{
ebmc_propertiest product(
  const requestt &,
  transition_systemt &,
  transition_systemt *,
  message_handlert &);
}
#endif
