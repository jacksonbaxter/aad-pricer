# The acceptance tests, tests/acceptance/: what "done" means, from the outside, on generated
# inputs. scripts/check.sh --fast fails if one of them does not run. See cmake/AadpTargets.cmake for the
# helpers.
if(TARGET aadp_svi_chain_adjoint AND TARGET aadp_local_vol_ad)
  # The Greeks against bumped prices on the same paths and against closed forms.
  aadp_test(aadp_acceptance_greeks_test
    SOURCES tests/acceptance/greeks_test.cpp
    LINK aadp_svi_chain_adjoint aadp_ad aadp_oracle_lib aadp_test_support
    LABELS acceptance)
  # Quotes, fit, price and quote sensitivities, against bumping a quote and calibrating again.
  aadp_test(aadp_acceptance_quote_sensitivities_test
    SOURCES tests/acceptance/quote_sensitivities_test.cpp
    LINK aadp_svi_chain_adjoint aadp_local_vol_ad
    LABELS acceptance)
endif()
if(TARGET aadp_local_vol AND TARGET aadp_quadrature_lib)
  # The prices against closed forms and numerical integration.
  aadp_test(aadp_acceptance_prices_test
    SOURCES tests/acceptance/prices_test.cpp
    LINK aadp_local_vol aadp_svi aadp_oracle_lib aadp_quadrature_lib
    LABELS acceptance)
endif()
if(TARGET aadp_simd_ad)
  # The same bits for any thread count and SIMD width. simd, so CI's lane matrix runs it too.
  aadp_test(aadp_acceptance_same_bits_test
    SOURCES tests/acceptance/same_bits_test.cpp
    LINK aadp_simd_ad
    LABELS acceptance simd)
endif()
foreach(_aadp_sized IN ITEMS aadp_acceptance_greeks_test aadp_acceptance_prices_test
                             aadp_acceptance_quote_sensitivities_test
                             aadp_acceptance_same_bits_test)
  if(TARGET ${_aadp_sized})
    # Full size only in release. Elsewhere, fewer generated inputs, with the same tolerances.
    target_compile_definitions(${_aadp_sized} PRIVATE
      AADP_SMOKE_SIZE=$<IF:$<CONFIG:Release>,0,1>)
  endif()
endforeach()
