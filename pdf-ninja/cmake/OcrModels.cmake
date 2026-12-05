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
