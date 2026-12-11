# The language models are bundled so recognition works offline, including on the first run.
set(PDF_NINJA_OCR_MODELS_DIR "${PROJECT_BINARY_DIR}/ocr-models" CACHE PATH
    "Directory for the pinned Tesseract language models (can be populated before configuring offline)")
set(_ocr_revision 87416418657359cb625c412a48b6e1d6d41c29bd)

function(pdf_ninja_ocr_model file hash)
    set(path "${PDF_NINJA_OCR_MODELS_DIR}/${file}")
    if(NOT EXISTS "${path}")
        file(MAKE_DIRECTORY "${PDF_NINJA_OCR_MODELS_DIR}")
        file(DOWNLOAD
            "https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/${_ocr_revision}/${file}"
            "${path}.part" EXPECTED_HASH "SHA256=${hash}" TLS_VERIFY ON TIMEOUT 90)
        file(RENAME "${path}.part" "${path}")
    endif()
    file(SHA256 "${path}" actual)
    if(NOT actual STREQUAL hash)
        message(FATAL_ERROR "Unexpected SHA-256 for the bundled OCR file ${file}")
    endif()
endfunction()

pdf_ninja_ocr_model(deu.traineddata 19d219bbb6672c869d20a9636c6816a81eb9a71796cb93ebe0cb1530e2cdb22d)
pdf_ninja_ocr_model(eng.traineddata 7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2)
pdf_ninja_ocr_model(LICENSE cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30)

# License of tessdata_best, from which the science model below is derived (Apache-2.0).
set(_best_license "${PDF_NINJA_OCR_MODELS_DIR}/tessdata-best-LICENSE")
set(_best_license_sha256 a6cba85bc92e0cff7a450b1d873c0eaa2e9fc96bf472df0247a26bec77bf3ff9)
if(NOT EXISTS "${_best_license}")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/tesseract-ocr/tessdata_best/e12c65a915945e4c28e237a9b52bc4a8f39a0cec/LICENSE"
        "${_best_license}.part" EXPECTED_HASH "SHA256=${_best_license_sha256}" TLS_VERIFY ON TIMEOUT 90)
    file(RENAME "${_best_license}.part" "${_best_license}")
endif()
file(SHA256 "${_best_license}" _best_license_actual)
if(NOT _best_license_actual STREQUAL _best_license_sha256)
    message(FATAL_ERROR "Unexpected SHA-256 for the tessdata_best license text")
endif()

# First-party science model of the profile "Science & Technology": fine-tuned from tessdata_best deu (Apache-2.0)
# with an extended alphabet, see docs/ADVANCED_OCR_DESIGN.md and tools/science-ocr-playground. It is not fetched
# from tessdata. Place sci.traineddata into PDF_NINJA_OCR_MODELS_DIR before configuring, or set
# PDF_NINJA_SCIENCE_MODEL_URL to a location that serves exactly this file. The SHA-256 below is checked either way.
set(PDF_NINJA_SCIENCE_MODEL_SHA256 93ef08fc7e3e12787d0075e84a5ab256f4f2bcd44c971b8fa7270adf9cc86205)
set(PDF_NINJA_SCIENCE_MODEL_URL "" CACHE STRING "Download location of sci.traineddata (checked against the pinned SHA-256)")
set(_sci "${PDF_NINJA_OCR_MODELS_DIR}/sci.traineddata")
if(NOT EXISTS "${_sci}" AND PDF_NINJA_SCIENCE_MODEL_URL)
    file(DOWNLOAD "${PDF_NINJA_SCIENCE_MODEL_URL}" "${_sci}.part"
         EXPECTED_HASH "SHA256=${PDF_NINJA_SCIENCE_MODEL_SHA256}" TLS_VERIFY ON TIMEOUT 90)
    file(RENAME "${_sci}.part" "${_sci}")
endif()
if(NOT EXISTS "${_sci}")
    message(FATAL_ERROR "The science OCR model ${_sci} is missing. Place sci.traineddata (SHA-256 "
                        "${PDF_NINJA_SCIENCE_MODEL_SHA256}) there or set PDF_NINJA_SCIENCE_MODEL_URL.")
endif()
file(SHA256 "${_sci}" _sci_actual)
if(NOT _sci_actual STREQUAL PDF_NINJA_SCIENCE_MODEL_SHA256)
    message(FATAL_ERROR "Unexpected SHA-256 for the bundled science OCR model ${_sci}: ${_sci_actual}")
endif()
